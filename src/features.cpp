#include "features.h"
#include "game.h"
#include "hooks.h"
#include "screenshot.h"
#include "autopilot.h"
#include "world.h"
#include "cinema.h"
#include "replay.h"
#include "overlay3d.h"
#include "pad.h"
#include "physics.h"
#include "audio.h"
#include "copwreck.h"
#include "spikes.h"
#include "input.h"
#include "lightcheck.h"
#include "menu.h"
#include "renderer.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

Renderer g_r;
Menu g_menu;
MenuInput g_in;
char g_ini[MAX_PATH];
bool g_chassisFixIni = false;  // [Physics] ChassisFix, applied at install so the first race already loads fixed cars
double g_lastT = 0;
DWORD g_frameTid = 0, g_tickTid = 0;

// ------------------------------------------------------------------------------ settings
struct Settings {
    int lang = 0;  // 0 = English (default), 1 = Deutsch
    int toggleVk = VK_F8;
    int boostVk = VK_LCONTROL;
    int slowVk = 'Q';
    int jumpVk = 'X';
    int freecamVk = VK_F7;
    int shotVk = VK_F12;
    bool shotMenu = false;  // screenshots include the menu (for documentation)
    int apVk = VK_F6;
    int theme = 0;
    bool rightSide = false;
    float scale = 1.0f;
    bool pauseInMenu = true;
    bool blockInput = true;
    bool overlay = true;
    bool overlaySpeed = false;
    bool kmh = true;
    bool freeRoamAuto = true;  // Free Roam switches itself on in the game's Free Run mode
    bool copsBig = false;      // 12 police cars instead of 8 (Free Run and single races)
    int copsMode = 0;          // police where the game has none: 0 off, 1 Free Run, 2 also single races
    int cutContent = 0;        // game::CUT_* bits, applied at game start only
    bool telemetry = false;    // BeamNG-style panel bottom left
    bool foldSections = true;  // Menyoo style: sections of a page open as their own sub-menus
    bool skipIdleIntro = true; // the front end's idle timeout (code 8) restarts the menu without the intro movie
    bool skipPadWarning = true; // no "your controller (%s) was not recognised properly" box at start
} S;

// Every user-visible text exists in both languages: L("Deutsch", "English").
inline const char* L(const char* de, const char* en) { return S.lang == 1 ? de : en; }

// automatic slow motion: a crash (sudden loss of forward speed) or a jump (all four wheel contact flags clear,
// wheel i at Car+0x79C + i*0x128, flag +0x100) slows the game's time scale down for a moment
bool g_autoSlow = false, g_autoSlowCrash = true, g_autoSlowJump = true;
float g_autoSlowFactor = 0.25f, g_autoSlowSecs = 1.5f;
double g_autoSlowUntil = 0;
const char* g_autoSlowWhy = "";

// victory fireworks: the game's own Burst / Bomb sparks / Explosion emitters over your car when you win
bool g_fireworks = true, g_fireworksPodium = false;

bool g_afterRaceCinema = true;  // the automatic replay after the race runs with the cinema camera

// the game's own -opentree switch (flag 0x83A69C): the career event dialog 0x498240 then starts locked events too
bool g_openTree = false;

extern int g_f7Mode;  // freecam key and photo mode settings, defined with the freecam
extern bool g_photoHud, g_photoBars, g_photoTime;

// chaos mode settings (the mode itself is further down)
bool g_chaos = false;
float g_chaosEvery = 20.0f, g_chaosDur = 12.0f;  // s
bool g_chaosHitMe = true;                        // effects that hit your own car
uint32_t g_chaosOff = 0;                         // bit = effect switched off

void ChaseLoad();
void ChaseSave();

void LoadSettings() {
    auto I = [](const char* k, int d) { return (int)GetPrivateProfileIntA("Menu", k, d, g_ini); };
    char buf[32];
    GetPrivateProfileStringA("Menu", "Language", "en", buf, sizeof(buf), g_ini);
    S.lang = (_stricmp(buf, "de") == 0) ? 1 : 0;
    S.toggleVk = I("ToggleKey", VK_F8);
    S.boostVk = I("BoostKey", VK_LCONTROL);
    S.slowVk = I("BulletTimeKey", 'Q');
    S.jumpVk = I("JumpKey", 'X');
    S.freecamVk = I("FreecamKey", VK_F7);
    g_f7Mode = I("FreecamKeyMode", 0) != 0 ? 1 : 0;
    g_photoHud = I("PhotoHideHud", 1) != 0;
    g_photoBars = I("PhotoBars", 1) != 0;
    g_photoTime = I("PhotoFreeze", 1) != 0;
    S.shotVk = I("ScreenshotKey", VK_F12);
    S.shotMenu = I("ScreenshotWithMenu", 0) != 0;
    S.apVk = I("AutopilotKey", VK_F6);
    S.freeRoamAuto = I("FreeRoamAuto", 1) != 0;
    S.copsMode = (std::min)((std::max)(I("CopsInOtherModes", 0), 0), 2);
    S.copsBig = I("LargePoliceForce", 0) != 0;
    copwreck::on = GetPrivateProfileIntA("Police", "WreckCops", 0, g_ini) != 0;
    copwreck::tough = (std::min)((std::max)((int)GetPrivateProfileIntA("Police", "WreckCopsTough", 1, g_ini), 0), 2);
    copwreck::radio = GetPrivateProfileIntA("Police", "WreckCopsRadio", 1, g_ini) != 0;
    spikes::heliDrops = (std::min)((std::max)((int)GetPrivateProfileIntA("Police", "HeliDrops", 0, g_ini), 0), 3);
    S.cutContent = I("CutContent", 0) & 7;
    S.telemetry = I("Telemetry", 0) != 0;
    S.foldSections = I("SectionsAsSubmenus", 1) != 0;
    S.skipIdleIntro = I("SkipIdleIntro", 1) != 0;
    S.skipPadWarning = I("SkipPadWarning", 1) != 0;
    g_fireworks = I("Fireworks", 1) != 0;
    g_fireworksPodium = I("FireworksPodium", 0) != 0;
    g_chaosEvery = (float)I("ChaosEvery", 20);
    g_chaosDur = (float)I("ChaosDuration", 12);
    g_chaosHitMe = I("ChaosHitMe", 1) != 0;
    g_chaosOff = (uint32_t)I("ChaosOff", 0);
    {
        int a = I("AutoSlowMo", 6);  // bit 0 on, bit 1 crash, bit 2 jump
        g_autoSlow = (a & 1) != 0, g_autoSlowCrash = (a & 2) != 0, g_autoSlowJump = (a & 4) != 0;
    }
    pad::cfg.menus = I("PadInGameMenus", 1) != 0;
    replay::pauseReplayButton = I("PauseReplayButton", 1) != 0;
    replay::afterRace = I("ReplayAfterRace", 0) != 0;
    g_afterRaceCinema = I("ReplayAfterRaceCinema", 1) != 0;
    g_openTree = I("OpenCareer", 0) != 0;
    S.theme = I("Theme", 0);
    S.rightSide = I("RightSide", 0) != 0;
    GetPrivateProfileStringA("Menu", "Scale", "1.0", buf, sizeof(buf), g_ini);
    S.scale = (float)atof(buf);
    if (S.scale < 0.6f || S.scale > 1.6f) S.scale = 1.0f;
    S.pauseInMenu = I("PauseInMenu", 1) != 0;
    S.blockInput = I("BlockGameInput", 1) != 0;
    S.overlay = I("Overlay", 1) != 0;
    S.overlaySpeed = I("OverlaySpeed", 0) != 0;
    S.kmh = I("Kmh", 1) != 0;

    // cinema camera and car detail (own sections, so the [Menu] keys stay short)
    auto C = [](const char* k, int d) { return (int)GetPrivateProfileIntA("Cinema", k, d, g_ini); };
    auto CF = [](const char* k, float d, float lo, float hi) {
        char def[32], b[32];
        sprintf_s(def, "%.3f", d);
        GetPrivateProfileStringA("Cinema", k, def, b, sizeof(b), g_ini);
        float v = (float)atof(b);
        return std::isfinite(v) && v >= lo && v <= hi ? v : d;
    };
    cinema::Config& c = cinema::cfg;
    c.style = C("Style", c.style) ? cinema::STYLE_DIRECTOR : cinema::STYLE_CLASSIC;
    c.shake = CF("Handheld", c.shake, 0.0f, 2.0f);
    c.operatorLag = CF("Operator", c.operatorLag, 0.0f, 2.0f);
    c.gestures = CF("ZoomGestures", c.gestures, 0.0f, 2.0f);
    c.pace = CF("Pace", c.pace, 0.5f, 2.0f);
    c.blend = CF("SoftTransitions", c.blend, 0.0f, 1.0f);
    int types = C("ShotTypes", (1 << cinema::SHOT_COUNT) - 1);
    int known = C("ShotTypesCount", 6);  // types added after the INI was written start switched on
    for (int i = known; i < cinema::SHOT_COUNT; ++i) types |= 1 << i;
    for (int i = 0; i < cinema::SHOT_COUNT; ++i) c.types[i] = (types >> i) & 1;
    c.focusOthers = C("FocusOthers", 1) != 0;
    g_chassisFixIni = GetPrivateProfileIntA("Physics", "ChassisFix", 0, g_ini) != 0;
    audio::engine.fix = GetPrivateProfileIntA("Audio", "EngineFix", 0, g_ini) != 0;
    audio::mutePoliceRadio = GetPrivateProfileIntA("Audio", "MutePoliceRadio", 0, g_ini) != 0;
    audio::engine.fixLevel = (int)GetPrivateProfileIntA("Audio", "EngineFixLevel", 11, g_ini);
    if (audio::engine.fixLevel < 4 || audio::engine.fixLevel > 30) audio::engine.fixLevel = 11;
    if (C("Revision", 0) < 23) {  // v0.22 test: hard cuts look better, scenery cutaways hang at dull spots
        c.blend = 0.0f;
        c.types[cinema::SHOT_SCENERY] = false;
    }
    c.keepOnRoad = C("KeepOnRoad", 1) != 0;
    c.log = C("ShotLog", 1) != 0;
    c.height = CF("Height", c.height, 0.5f, 40.0f);
    c.outward = CF("Outward", c.outward, 0.0f, 20.0f);
    c.side = C("Side", c.side);
    if (c.side < 0 || c.side > 2) c.side = cinema::SIDE_GAME;
    c.varied = C("Varied", 1) != 0;
    c.zoom = C("Zoom", c.zoom);
    if (c.zoom < 0 || c.zoom > 2) c.zoom = cinema::ZOOM_TV;
    c.fov = CF("Fov", c.fov, 10.0f, 90.0f);
    c.frame = CF("PictureWidth", c.frame, 3.0f, 40.0f);
    c.hold = CF("CutAfter", c.hold, 5.0f, 100.0f);
    world::vis.carLod = (int)GetPrivateProfileIntA("World", "CarDetail", world::vis.carLod, g_ini);
    if (world::vis.carLod < 0 || world::vis.carLod > 3) world::vis.carLod = 2;
    world::vis.carLodZoom = GetPrivateProfileIntA("World", "CarDetailZoom", 1, g_ini) != 0;
    {
        int sm = (int)GetPrivateProfileIntA("World", "ShadowMinSun", 15, g_ini);
        world::shadowMinSun = (float)(sm < 1 ? 1 : sm > 60 ? 60 : sm);
        world::trackLight.on = GetPrivateProfileIntA("World", "TrackLight", 1, g_ini) != 0;
        int tl = (int)GetPrivateProfileIntA("World", "TrackLightPercent", 100, g_ini);
        world::trackLight.amount = (tl < 0 ? 0 : tl > 150 ? 150 : tl) / 100.0f;
        world::lamps.on = GetPrivateProfileIntA("World", "LampLight", 1, g_ini) != 0;
        world::vis.tailLights = GetPrivateProfileIntA("World", "TailLights", 1, g_ini) != 0;
        world::lamps.cops = GetPrivateProfileIntA("World", "LampLightCops", 1, g_ini) != 0;
        int lp = (int)GetPrivateProfileIntA("World", "LampLightPercent", 100, g_ini), lr = (int)GetPrivateProfileIntA("World", "LampReach", 60, g_ini);
        world::lamps.power = (lp < 0 ? 0 : lp > 200 ? 200 : lp) / 100.0f;
        world::lamps.reach = (float)(lr < 20 ? 20 : lr > 150 ? 150 : lr);
        lightcheck::withShot = GetPrivateProfileIntA("World", "LightCheck", 0, g_ini) != 0;
        std::string folder = g_ini;
        lightcheck::Init((folder.substr(0, folder.find_last_of('\\') + 1) + "HP2Menu_Light").c_str());
    }
    {  // the look of the rain (on / off is not kept, like the day cycle and the storm)
        auto RF = [](const char* k, float d, float lo, float hi) {
            char def[32], b[32];
            sprintf_s(def, "%.3f", d);
            GetPrivateProfileStringA("Rain", k, def, b, sizeof(b), g_ini);
            float v = (float)atof(b);
            return std::isfinite(v) && v >= lo && v <= hi ? v : d;
        };
        auto RI = [](const char* k, int d, int lo, int hi) {
            int v = (int)GetPrivateProfileIntA("Rain", k, d, g_ini);
            return v >= lo && v <= hi ? v : d;
        };
        world::RainCfg& r = world::rain;
        r.amount = RF("Amount", r.amount, 0.05f, 1.0f);
        r.maxDrops = RI("MaxDrops", r.maxDrops, 40, 1500);
        r.streak = RF("StreakLength", r.streak, 0.0f, 3.0f);
        r.radius = RF("Box", r.radius, 5.0f, 20.0f);
        r.speed = RF("FallSpeed", r.speed, 3.0f, 30.0f);
        r.size = RF("DropWidth", r.size, 0.004f, 0.15f);
        r.opacity = RF("Opacity", r.opacity, 0.1f, 1.0f);
        r.wind = RF("Wind", r.wind, 0.0f, 20.0f);
        r.windDir = RF("WindDir", r.windDir, 0.0f, 359.0f);
        r.lens = RI("Lens", r.lens ? 1 : 0, 0, 1) != 0;
        r.lensRate = RF("LensRate", r.lensRate, 0.0f, 8.0f);
        r.lensSize = RF("LensSize", r.lensSize, 0.03f, 0.3f);
        r.grey = RI("GreySky", r.grey ? 1 : 0, 0, 1) != 0;
        r.art = RI("Texture", r.art, -1, 20);
        r.lensArt = RI("LensTexture", r.lensArt, -1, 20);
        r.spray = RI("Spray", r.spray ? 1 : 0, 0, 1) != 0;
        r.sprayAmt = RF("SprayAmount", r.sprayAmt, 0.0f, 2.0f);
        r.wetGrip = RF("WetGrip", r.wetGrip, 0.0f, 0.6f);
        r.noise = RI("Noise", r.noise ? 1 : 0, 0, 1) != 0;
        r.noiseSfx = RI("NoiseSound", r.noiseSfx, -1, 127);
        r.noiseWind = RI("NoiseWind", r.noiseWind ? 1 : 0, 0, 1) != 0;
        r.motion = RF("CameraMotion", r.motion, 0.0f, 2.0f);
        r.noiseVol = RF("NoiseVolume", r.noiseVol, 0.0f, 1.0f);
        r.noisePitch = RI("NoisePitch", r.noisePitch, 16, 100);
        world::storm.rain = RI("StormRain", 1, 0, 1) != 0;
    }
    {  // the snow, the same way
        auto WF = [](const char* k, float d, float lo, float hi) {
            char def[32], b[32];
            sprintf_s(def, "%.3f", d);
            GetPrivateProfileStringA("Snow", k, def, b, sizeof(b), g_ini);
            float v = (float)atof(b);
            return std::isfinite(v) && v >= lo && v <= hi ? v : d;
        };
        auto WI = [](const char* k, int d, int lo, int hi) {
            int v = (int)GetPrivateProfileIntA("Snow", k, d, g_ini);
            return v >= lo && v <= hi ? v : d;
        };
        world::SnowCfg& s = world::snow;
        s.amount = WF("Amount", s.amount, 0.05f, 1.0f), s.maxFlakes = WI("MaxFlakes", s.maxFlakes, 40, 3000), s.radius = WF("Box", s.radius, 5.0f, 20.0f);
        s.speed = WF("FallSpeed", s.speed, 0.4f, 6.0f), s.sway = WF("Drift", s.sway, 0.0f, 3.0f), s.size = WF("FlakeSize", s.size, 0.005f, 0.1f);
        s.opacity = WF("Opacity", s.opacity, 0.1f, 1.0f), s.wind = WF("Wind", s.wind, 0.0f, 20.0f), s.windDir = WF("WindDir", s.windDir, 0.0f, 359.0f);
        s.art = WI("Texture", s.art, 0, 20), s.grey = WI("GreySky", s.grey, 0, 1) != 0, s.ground = WI("Ground", s.ground, 0, 1) != 0;
        s.cover = WF("Cover", s.cover, 0.1f, 1.0f), s.road = WF("Road", s.road, 0.0f, 1.0f), s.trees = WF("Trees", s.trees, 0.0f, 1.0f);
        s.settle = WF("SettleSeconds", s.settle, 0.0f, 300.0f), s.slip = WF("Slippery", s.slip, 0.0f, 0.6f);
        // 0.30 was the default until the v0.36 test: braking hardly worked with it
        if (C("Revision", 0) < 24 && s.slip > 0.295f && s.slip < 0.305f) s.slip = world::SnowCfg().slip;
        s.spray = WI("Spray", s.spray, 0, 1) != 0, s.sprayAmt = WF("SprayAmount", s.sprayAmt, 0.0f, 2.0f), s.noise = WI("WindNoise", s.noise, 0, 1) != 0;
    }
    auto PF =[](const char* k, float d, float lo, float hi) {
        char def[32], b[32];
        sprintf_s(def, "%.3f", d);
        GetPrivateProfileStringA("Pad", k, def, b, sizeof(b), g_ini);
        float v = (float)atof(b);
        return std::isfinite(v) && v >= lo && v <= hi ? v : d;
    };
    pad::cfg.drive = GetPrivateProfileIntA("Pad", "Drive", 1, g_ini) != 0;
    pad::cfg.muteGamePad = GetPrivateProfileIntA("Pad", "MuteGamePad", 1, g_ini) != 0;
    ChaseLoad();
    pad::cfg.deadzone = PF("SteerDeadzone", pad::cfg.deadzone, 0.0f, 0.5f);
    pad::cfg.curve = PF("SteerCurve", pad::cfg.curve, 1.0f, 3.0f);
    pad::cfg.triggerDz = PF("TriggerDeadzone", pad::cfg.triggerDz, 0.0f, 0.4f);
}

// SaveSettings runs on every step of a slider: only what really changed goes to the file (each write opens it anew)
void IniPut(const char* sec, const char* key, const char* val) {
    static std::map<std::string, std::string> written;
    std::string id = std::string(sec) + "|" + key;
    auto it = written.find(id);
    if (it != written.end() && it->second == val) return;
    if (WritePrivateProfileStringA(sec, key, val, g_ini)) written[id] = val;
}

void SaveSettings() {
    auto W = [](const char* k, int v) {
        char b[32];
        sprintf_s(b, "%d", v);
        IniPut("Menu", k, b);
    };
    char b[32];
    IniPut("Menu", "Language", S.lang == 1 ? "de" : "en");
    W("ToggleKey", S.toggleVk);
    W("BoostKey", S.boostVk);
    W("BulletTimeKey", S.slowVk);
    W("JumpKey", S.jumpVk);
    W("FreecamKey", S.freecamVk);
    W("FreecamKeyMode", g_f7Mode);
    W("PhotoHideHud", g_photoHud ? 1 : 0);
    W("PhotoBars", g_photoBars ? 1 : 0);
    W("PhotoFreeze", g_photoTime ? 1 : 0);
    W("ScreenshotKey", S.shotVk);
    W("ScreenshotWithMenu", S.shotMenu ? 1 : 0);
    W("AutopilotKey", S.apVk);
    W("FreeRoamAuto", S.freeRoamAuto ? 1 : 0);
    W("CopsInOtherModes", S.copsMode);
    W("LargePoliceForce", S.copsBig ? 1 : 0);
    W("CutContent", S.cutContent);
    W("Telemetry", S.telemetry ? 1 : 0);
    W("SectionsAsSubmenus", S.foldSections ? 1 : 0);
    W("SkipIdleIntro", S.skipIdleIntro ? 1 : 0);
    W("SkipPadWarning", S.skipPadWarning ? 1 : 0);
    W("Fireworks", g_fireworks ? 1 : 0);
    W("FireworksPodium", g_fireworksPodium ? 1 : 0);
    W("ChaosEvery", (int)g_chaosEvery);
    W("ChaosDuration", (int)g_chaosDur);
    W("ChaosHitMe", g_chaosHitMe ? 1 : 0);
    W("ChaosOff", (int)g_chaosOff);
    W("AutoSlowMo", (g_autoSlow ? 1 : 0) | (g_autoSlowCrash ? 2 : 0) | (g_autoSlowJump ? 4 : 0));
    W("PadInGameMenus", pad::cfg.menus ? 1 : 0);
    {
        char v[32];
        IniPut("Pad", "Drive", pad::cfg.drive ? "1" : "0");
        IniPut("Pad", "MuteGamePad", pad::cfg.muteGamePad ? "1" : "0");
        ChaseSave();
        sprintf_s(v, "%.2f", pad::cfg.deadzone);
        IniPut("Pad", "SteerDeadzone", v);
        sprintf_s(v, "%.2f", pad::cfg.curve);
        IniPut("Pad", "SteerCurve", v);
        sprintf_s(v, "%.2f", pad::cfg.triggerDz);
        IniPut("Pad", "TriggerDeadzone", v);
    }
    W("PauseReplayButton", replay::pauseReplayButton ? 1 : 0);
    W("ReplayAfterRace", replay::afterRace ? 1 : 0);
    W("ReplayAfterRaceCinema", g_afterRaceCinema ? 1 : 0);
    W("OpenCareer", g_openTree ? 1 : 0);
    W("Theme", S.theme);
    W("RightSide", S.rightSide);
    sprintf_s(b, "%.2f", S.scale);
    IniPut("Menu", "Scale", b);
    W("PauseInMenu", S.pauseInMenu);
    W("BlockGameInput", S.blockInput);
    W("Overlay", S.overlay);
    W("OverlaySpeed", S.overlaySpeed);
    W("Kmh", S.kmh);

    auto CI = [](const char* k, int v) {
        char b[32];
        sprintf_s(b, "%d", v);
        IniPut("Cinema", k, b);
    };
    auto CW = [](const char* k, float v) {
        char b[32];
        sprintf_s(b, "%.2f", v);
        IniPut("Cinema", k, b);
    };
    const cinema::Config& c = cinema::cfg;
    CI("Style", c.style);
    CW("Handheld", c.shake);
    CW("Operator", c.operatorLag);
    CW("ZoomGestures", c.gestures);
    CW("Pace", c.pace);
    CW("SoftTransitions", c.blend);
    int types = 0;
    for (int i = 0; i < cinema::SHOT_COUNT; ++i) types |= c.types[i] ? 1 << i : 0;
    CI("ShotTypes", types);
    CI("ShotTypesCount", cinema::SHOT_COUNT);
    CI("FocusOthers", c.focusOthers);
    CI("Revision", 24);
    IniPut("Physics", "ChassisFix", phys::ChassisFix() ? "1" : "0");
    IniPut("Audio", "EngineFix", audio::engine.fix ? "1" : "0");
    IniPut("Audio", "MutePoliceRadio", audio::mutePoliceRadio ? "1" : "0");
    {
        char lvl[16];
        sprintf_s(lvl, "%d", audio::engine.fixLevel);
        IniPut("Audio", "EngineFixLevel", lvl);
    }
    CI("KeepOnRoad", c.keepOnRoad);
    CI("ShotLog", c.log);
    CW("Height", c.height);
    CW("Outward", c.outward);
    CI("Side", c.side);
    CI("Varied", c.varied);
    CI("Zoom", c.zoom);
    CW("Fov", c.fov);
    CW("PictureWidth", c.frame);
    CW("CutAfter", c.hold);
    sprintf_s(b, "%d", world::vis.carLod);
    IniPut("World", "CarDetail", b);
    IniPut("World", "CarDetailZoom", world::vis.carLodZoom ? "1" : "0");
    sprintf_s(b, "%d", (int)(world::shadowMinSun + 0.5f));
    IniPut("World", "ShadowMinSun", b);
    IniPut("World", "TrackLight", world::trackLight.on ? "1" : "0");
    sprintf_s(b, "%d", (int)(world::trackLight.amount * 100.0f + 0.5f));
    IniPut("World", "TrackLightPercent", b);
    IniPut("World", "LampLight", world::lamps.on ? "1" : "0");
    IniPut("World", "TailLights", world::vis.tailLights ? "1" : "0");
    IniPut("World", "LightCheck", lightcheck::withShot ? "1" : "0");
    IniPut("World", "LampLightCops", world::lamps.cops ? "1" : "0");
    IniPut("Police", "WreckCops", copwreck::on ? "1" : "0");
    IniPut("Police", "WreckCopsTough", copwreck::tough == 0 ? "0" : copwreck::tough == 1 ? "1" : "2");
    IniPut("Police", "WreckCopsRadio", copwreck::radio ? "1" : "0");
    IniPut("Police", "HeliDrops", std::to_string(spikes::heliDrops).c_str());
    sprintf_s(b, "%d", (int)(world::lamps.power * 100.0f + 0.5f));
    IniPut("World", "LampLightPercent", b);
    sprintf_s(b, "%d", (int)(world::lamps.reach + 0.5f));
    IniPut("World", "LampReach", b);
    const world::RainCfg& r = world::rain;
    auto RW = [&b](const char* k, float v) {
        sprintf_s(b, "%.3f", v);
        IniPut("Rain", k, b);
    };
    auto RWI = [&b](const char* k, int v) {
        sprintf_s(b, "%d", v);
        IniPut("Rain", k, b);
    };
    RW("Amount", r.amount), RWI("MaxDrops", r.maxDrops), RW("StreakLength", r.streak), RW("Box", r.radius), RW("FallSpeed", r.speed), RW("DropWidth", r.size);
    RW("Opacity", r.opacity), RW("Wind", r.wind), RW("WindDir", r.windDir), RWI("Lens", r.lens), RW("LensRate", r.lensRate);
    RW("LensSize", r.lensSize), RWI("GreySky", r.grey), RWI("Texture", r.art), RWI("LensTexture", r.lensArt);
    RWI("Spray", r.spray), RW("SprayAmount", r.sprayAmt), RW("WetGrip", r.wetGrip), RWI("Noise", r.noise), RW("NoiseVolume", r.noiseVol),
        RWI("NoisePitch", r.noisePitch), RWI("NoiseSound", r.noiseSfx), RWI("NoiseWind", r.noiseWind), RW("CameraMotion", r.motion);
    RWI("StormRain", world::storm.rain);
    const world::SnowCfg& s = world::snow;
    auto WW = [&b](const char* k, float v) {
        sprintf_s(b, "%.3f", v);
        IniPut("Snow", k, b);
    };
    auto WWI = [&b](const char* k, int v) {
        sprintf_s(b, "%d", v);
        IniPut("Snow", k, b);
    };
    WW("Amount", s.amount), WWI("MaxFlakes", s.maxFlakes), WW("Box", s.radius), WW("FallSpeed", s.speed), WW("Drift", s.sway), WW("FlakeSize", s.size);
    WW("Opacity", s.opacity), WW("Wind", s.wind), WW("WindDir", s.windDir), WWI("Texture", s.art), WWI("GreySky", s.grey), WWI("Ground", s.ground);
    WW("Cover", s.cover), WW("Road", s.road), WW("Trees", s.trees), WW("SettleSeconds", s.settle), WW("Slippery", s.slip);
    WWI("Spray", s.spray), WW("SprayAmount", s.sprayAmt), WWI("WindNoise", s.noise);
}

// ------------------------------------------------------------------------------ helpers
std::string F(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}

float ToUnit(float mps) { return S.kmh ? mps * 3.6f : mps * 2.236936f; }
const char* Unit() { return S.kmh ? "km/h" : "mph"; }

std::string KeyName(int vk) {
    if (!vk) return "-";
    UINT sc = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    if (vk == VK_RCONTROL || vk == VK_RMENU || (vk >= VK_PRIOR && vk <= VK_DELETE)) sc |= 0x100;  // extended keys
    char name[64] = {};
    if (sc && GetKeyNameTextA((LONG)(sc << 16), name, sizeof(name)) > 0) return name;
    return F("VK %d", vk);
}

// A value we force every sim tick while active; the game's own value is restored afterwards.
template <class T>
struct Forced {
    bool active = false;
    T value{};
    T saved{};
    bool haveSaved = false;
    uintptr_t addr = 0;
    void Apply(uintptr_t a) {
        if (!a) return;
        if (a != addr) { addr = a; haveSaved = false; }
        T live;
        if (!util::Read(a, live)) return;
        if (!haveSaved || live != value) { saved = live; haveSaved = true; }  // game (re)loaded its value
        if (live != value) util::Write(a, value);
    }
    void Release() {
        if (addr && haveSaved) {
            T live;
            if (util::Read(addr, live) && live == value) util::Write(addr, saved);
        }
        haveSaved = false;
        addr = 0;
    }
    void Tick(uintptr_t a) { if (active) Apply(a); else if (addr) Release(); }
};

// ------------------------------------------------------------------------------ cheat state
// vehicle
bool g_boost = true;
float g_boostAccel = 15.0f;  // m/s^2 extra while the boost key is held
volatile bool g_boostHeld = false;
bool g_cruise = false;            // cruise control: pushes the car up to the set speed, never brakes
float g_cruiseKmh = 120.0f;
float g_cruiseAccel = 6.0f;       // m/s^2 at most
float g_cruiseLastSp = 0.0f;
int g_cruiseBrakeTicks = 0;
volatile bool g_cruiseDropped = false;  // set by the tick when braking switched it off (toast in OnFrame)
bool g_jump = true;
float g_jumpSpeed = 12.0f;   // m/s upwards
bool g_noDamage = false;
bool g_twoWheels = false;    // holds the car on two wheels (pre-tick)
int g_twoWheelSide = 0;      // 0 = left wheels on the ground, 1 = right
float g_twoWheelDeg = 38.0f;
bool g_spin = false;         // pirouette: forces the yaw rate (pre-tick)
float g_spinDeg = 90.0f;     // degrees per second, sign = direction
int g_tyreSel = 0;
struct Waypoint {
    bool have = false;
    int node = -1;                    // streaming node when saved (search hint for the teleport)
    game::Placement p;
};
constexpr int kWaypoints = 5;
Waypoint g_wp[kWaypoints];            // belong to the track of the current race
int g_wpSel = 1;                      // 1-based in the menu
float g_tpX = 0.0f, g_tpZ = 0.0f;     // coordinate teleport target
float g_tpYaw = 0.0f;                 // its heading in degrees (0 = +Z, 90 = +X)
bool g_tpUseYaw = false;

struct Tuning {
    float mass = 1.0f, downforce = 1.0f;
    bool rearSlideOn = false;
    float rearSlide = 1.0f;
    bool governorOff = false;  // the drive split lives on the physics pages now (phys::Cfg::drive, with the wheel flags)
    bool Active() const { return mass != 1.0f || downforce != 1.0f || rearSlideOn || governorOff; }
} g_tune;
struct CarOrig {
    uintptr_t car = 0;
    float mass, frontDF, rearDF, rearSlide, governor, frontDrive;
} g_orig;
bool g_tuneApplied = false;
float g_lastMass = 0.0f;  // what we wrote last tick, to notice when the game reloads the car

// cops
Forced<int> g_freezeCops;   // written while g_freezeCopsOn or g_freezeAI
bool g_freezeCopsOn = false;  // cops only: racers get the AIRacer::vf40 bypass
bool g_freezeAI = false;      // the plain switch: cops and racers stand still
Forced<uint8_t> g_copsWin;
Forced<float> g_bustRadius;   // unbustable -> 0
Forced<float> g_radarFwd, g_radarRev;
bool g_endlessChase = false, g_noHold = false;
int g_levelLock = 0;  // 0 = off
Forced<uint8_t> g_forceRoadblock;   // g_chase_forceRoadblockStrategy
Forced<int> g_startLevel;           // [roadblock] startPursuitLevel

// Pursuit values the game loads from AI\AIChaseDefs.ini / racetune.ini at every race start (AIChase loader 0x4ACBE0,
// AISystem::LoadRaceTuning 0x4C84F0) or resets there (ChaseManager::Reset 0x4AA960). A value the user changed is
// written again every tick, so it holds across races; saved in the INI section [Police].
struct ChaseVal {
    const char* key;
    const char *de, *en, *dde, *den;
    uintptr_t addr;      // absolute, or an offset into AI::System when ai is set
    bool ai, isFloat;
    float scale;         // raw = shown * scale (seconds -> ticks: 60)
    float mn, mx, step;
    const char* fmt;
    bool set = false;
    float val = 0;
    bool haveOrig = false;
    float orig = 0;      // raw value before the first change (restored by "default")
};
ChaseVal g_chaseVals[] = {
    {"TrapCops", "Wartende Radar-Cops", "Waiting radar cops",
     "So viele Cops warten gleichzeitig mit Radar am Straßenrand (Spiel: 1, als Cop 0). Mehr heißt: du wirst schneller erwischt. Begrenzt durch die Radarplätze der Strecke und 8 freie Cops.",
     "How many cops wait at the roadside with radar at the same time (game: 1, as a cop 0). More means you get caught sooner. Limited by the track's radar spots and 8 free cops.",
     0x7033B8, false, false, 1.0f, 0, 8, 1, "%.0f"},
    {"FirstCop", "Erster Radar-Cop nach", "First radar cop after",
     "AIChaseDefs initialSpawnDelay: so lange nach dem Start bleibt die Strecke frei von Radar-Cops (Spiel: 30 s).",
     "AIChaseDefs initialSpawnDelay: for this long after the start no radar cops are placed (game: 30 s).",
     0x703090, false, false, 60.0f, 0, 180, 5, "%.0f s"},
    {"BackupMin", "Verstärkung frühestens nach", "Backup at the earliest after",
     "[roadblock] secondsMinBackupWait: die geplante Verstärkung einer Verfolgung kommt zufällig zwischen frühestens und spätestens (Spiel: 10 s), oder sobald die Hälfte der Fluchtzeit um ist.",
     "[roadblock] secondsMinBackupWait: a pursuit's planned backup comes at a random time between earliest and latest (game: 10 s), or once half of the escape time is over.",
     0x703098, false, false, 60.0f, 0, 120, 1, "%.0f s"},
    {"BackupMax", "Verstärkung spätestens nach", "Backup at the latest after",
     "[roadblock] secondsMaxBackupWait (Spiel: 15 s). Kleiner als „frühestens“ ergibt keinen Sinn.",
     "[roadblock] secondsMaxBackupWait (game: 15 s). Less than 'earliest' makes no sense.",
     0x703094, false, false, 60.0f, 0, 180, 1, "%.0f s"},
    {"HeliDelay", "Hubschrauber kommt nach", "Helicopter arrives after",
     "[helicopter] helicopterActivationDelay: so lange läuft eine Verfolgung, bevor das Spiel den Hubschrauber schickt (ab Stufe mit Hubschrauber).",
     "[helicopter] helicopterActivationDelay: how long a pursuit runs before the game sends the helicopter (from the levels that use it).",
     0x703054, false, false, 60.0f, 0, 300, 5, "%.0f s"},
    {"Escape1", "Fluchtzeit Stufe 1", "Escape time level 1",
     "pursuitLevel_1_Duration: so lange musst du auf dieser Stufe entkommen (der Countdown hält unter 20 %, solange ein Cop droht).",
     "pursuitLevel_1_Duration: how long you must get away at this level (the countdown holds below 20 % while a cop threatens you).",
     0x6998F0, false, false, 1.0f, 5, 600, 5, "%.0f s"},
    {"Escape2", "Fluchtzeit Stufe 2", "Escape time level 2", "pursuitLevel_2_Duration.", "pursuitLevel_2_Duration.",
     0x6998F4, false, false, 1.0f, 5, 600, 5, "%.0f s"},
    {"Escape3", "Fluchtzeit Stufe 3", "Escape time level 3", "pursuitLevel_3_Duration.", "pursuitLevel_3_Duration.",
     0x6998F8, false, false, 1.0f, 5, 600, 5, "%.0f s"},
    {"Escape4", "Fluchtzeit Stufe 4", "Escape time level 4", "pursuitLevel_4_Duration.", "pursuitLevel_4_Duration.",
     0x6998FC, false, false, 1.0f, 5, 600, 5, "%.0f s"},
    {"Escape5", "Fluchtzeit Stufe 5", "Escape time level 5", "pursuitLevel_5_Duration.", "pursuitLevel_5_Duration.",
     0x699900, false, false, 1.0f, 5, 600, 5, "%.0f s"},
    {"Grace", "Schonfrist nach einer Verfolgung", "Grace period after a pursuit",
     "racetune Perp.gracePeriod: so lange startet nach einer Verfolgung keine neue per Radar.",
     "racetune Perp.gracePeriod: for this long after a pursuit no new one starts by radar.",
     0x14A7C, true, true, 1.0f, 0, 120, 1, "%.0f s"},
    {"FinishImmunity", "Schutz vor dem Ziel", "Protection before the finish",
     "SecondsImmunityBeforeFinish: kurz vor dem Ziel löst das Radar keine Verfolgung mehr aus (Spiel: 20).",
     "SecondsImmunityBeforeFinish: shortly before the finish the radar no longer starts pursuits (game: 20).",
     0x699930, false, false, 1.0f, 0, 120, 1, "%.0f"},
    {"SpawnDist", "Cop-Einsatzabstand", "Cop spawn distance",
     "copSpawnDistanceThreshold: in diesem Umkreis setzt und verwendet das Spiel Radar-Cops (Spiel: 350 m).",
     "copSpawnDistanceThreshold: the radius in which the game places and reuses radar cops (game: 350 m).",
     0x699928, false, true, 1.0f, 50, 1500, 25, "%.0f m"},
    {"RadarMin", "Radar-Mindestreichweite", "Minimum radar range",
     "Radarreichweite = max(dieser Wert, Tempo × Radar-Vorlauf).",
     "Radar range = max(this value, speed × radar lead time).",
     0x699904, false, true, 1.0f, 0, 400, 5, "%.0f m"},
    {"RadarLimit", "Radar-Tempolimit", "Radar speed limit",
     "Ab diesem Tempo löst ein Radar-Cop eine Verfolgung aus. „Radar ignoriert dich“ hat Vorrang.",
     "From this speed a radar cop starts a pursuit. 'Radar ignores you' wins.",
     game::kRadarFwdMph, false, true, 1.0f, 0, 250, 5, "%.0f mph"},
};
constexpr int kChaseVals = sizeof(g_chaseVals) / sizeof(g_chaseVals[0]);

uintptr_t ChaseAddr(const ChaseVal& c) {
    if (!c.ai) return c.addr;
    uintptr_t ai = game::AISystem();
    return ai ? ai + c.addr : 0;
}
bool ChaseReadRaw(const ChaseVal& c, float& raw) {
    uintptr_t a = ChaseAddr(c);
    if (!a) return false;
    if (c.isFloat) return util::Read(a, raw);
    int i;
    if (!util::Read(a, i)) return false;
    raw = (float)i;
    return true;
}
void ChaseWriteRaw(const ChaseVal& c, float raw) {
    uintptr_t a = ChaseAddr(c);
    if (!a) return;
    if (c.isFloat) {
        float cur;
        if (util::Read(a, cur) && cur != raw) util::Write<float>(a, raw);
    } else {
        int v = (int)lrintf(raw), cur;
        if (util::Read(a, cur) && cur != v) util::Write<int>(a, v);
    }
}
int g_startLevelSel = 0;            // 0 = game decides
int g_rbFormation = 2;
bool g_noSpikes = false, g_copDriver = false;  // code patches

// AI racers
Forced<float> g_glueSlow, g_glueFast;

// other cars
uint32_t g_frozenMask = 0;            // bit i = cars[i] is held in place
game::Placement g_frozenAt[game::kMaxCars];
bool g_field = false;                 // force field around the player
float g_fieldRadius = 25.0f;          // m
float g_fieldPower = 40.0f;           // m/s^2 at the centre, negative = magnet
int g_fieldTarget = 0;                // Group: 0 cops, 1 racers, 2 traffic, 3 everyone
// chaos building blocks (sim thread, OtherCarsTick)
bool g_orbit = false;                 // cars circle around you
float g_orbitRadius = 15.0f, g_orbitSpeed = 1.2f;  // m, rad/s
int g_orbitTarget = 3;
uint32_t g_orbitMask = 0;             // cars captured by the orbit
float g_orbitPhase = 0.0f;
bool g_bounce = false;                // cars hop whenever they are on the ground
float g_bounceVy = 9.0f;              // m/s upwards per hop
int g_bounceTarget = 3;
bool g_bounceMe = false;
bool g_flats = false;                 // random tyre punctures
float g_flatsEvery = 15.0f;           // s
int g_flatsTarget = 1;
bool g_flatsMe = false;
int g_selCar = -1;                    // car shown on the single car page
int g_lastRaceClock = -1;             // to notice a race restart (clock jumps back, InitializeRace is not called)

// garage: applied to the race slots right before AISystem::InitializeRace
enum { GARAGE_ORIGINAL = -1, GARAGE_RANDOM = -2 };
int g_myModel = GARAGE_ORIGINAL;      // model id, or ORIGINAL / RANDOM
int g_mySkin = GARAGE_ORIGINAL;       // skin index, kSkinCop / kSkinHP, or ORIGINAL
int g_copModel = GARAGE_ORIGINAL;
int g_racerModel = GARAGE_ORIGINAL;
int g_spectate = -1, g_viewOrig = -1; // camera follows another car

// world
bool g_slowmo = false;
float g_slowmoFactor = 0.5f;
bool g_bulletTime = true;
float g_bulletFactor = 0.25f;
bool g_timeTouched = false;
bool g_freezeRaceClock = false;
int g_frozenRaceClock = -1;
bool g_freeRoam = false;          // PATCH_NOLAPS: no lap counting, no finish, no race end
uintptr_t g_freeRoamRace = 0;     // race object it was switched on for (a new race switches it off)
uintptr_t g_freeRoamAutoRace = 0; // race we already auto-enabled it for
bool g_noBust = false;            // PATCH_NOBUST: the bust timer never arrests
int g_bustMode = 0;               // 0 normal, 1 bar but no bust (PATCH_NOBUST), 2 impossible (bust radius 0)
bool g_skipCountdown = false;     // skips every countdown (pre-tick)
constexpr int kClockHoldMin = 600;    // ticks
float g_gravityMul = 1.0f;
float g_gravityOrig = 0.0f;   // read from the game the first time we change it
bool g_gravityTouched = false;

// ---- tilted gravity (RE-8 E.2): the game only knows a downward scalar (0x694C1C, applied as v.y -= g*dt at 0x444A42
// inside Body::PreparePhysicsStep 0x444930). A wrapper on its per-body call 0x4D5728 (body in ECX, plain call) adds
// (wanted - normal) * dt to the velocity of the chosen car bodies right after the game's own step. Wheels, suspension
// and contacts keep "down" as down - the cars slide, tip and fly, which is the point.
constexpr uintptr_t kBodyUpdCall = 0x4D5728, kBodyUpd = 0x444930, kGravityVal = 0x694C1C, kPhysDt = 0x65D690;
int g_tilt = 0;       // 0 normal, 1 right, 2 left, 3 forward, 4 backward, 5 upside down, 6 weightless, 7 slanted
int g_tiltWho = 0;    // 0 everyone, 1 only you, 2 everyone but you
bool g_tiltHooked = false;
volatile float g_tiltAdd[3] = {0, 0, 0};  // m/s² on top of the game's gravity, world axes
volatile uintptr_t g_tiltBody[24];
volatile int g_tiltN = 0;
typedef void(__fastcall* BodyUpdFn)(uintptr_t body, int edx);

void __fastcall BodyUpdHook(uintptr_t body, int) {
    ((BodyUpdFn)kBodyUpd)(body, 0);
    int n = g_tiltN;
    if (!g_tilt || n <= 0) return;
    for (int i = 0; i < n && i < 24; ++i) {
        if (g_tiltBody[i] != body) continue;
        float dt = *(float*)kPhysDt;
        if (!(dt > 0.0f && dt < 0.2f)) return;
        float* v = (float*)(body + game::BODY_VEL);
        v[0] += g_tiltAdd[0] * dt, v[1] += g_tiltAdd[1] * dt, v[2] += g_tiltAdd[2] * dt;
        return;
    }
}

void InstallTiltHook() {
    uint8_t want[5] = {0xE8, 0, 0, 0, 0};
    *(int32_t*)(want + 1) = (int32_t)(kBodyUpd - (kBodyUpdCall + 5));
    if (memcmp((void*)kBodyUpdCall, want, 5) != 0) {
        util::Log("Schwerkraft-Richtung: Aufruf bei %08X unbekannt, nicht installiert", (unsigned)kBodyUpdCall);
        return;
    }
    int32_t rel = (int32_t)((uintptr_t)&BodyUpdHook - (kBodyUpdCall + 5));
    g_tiltHooked = game::WriteCode(kBodyUpdCall + 1, &rel, 4);
    util::Log("Schwerkraft-Richtung: Hook bei %08X %s", (unsigned)kBodyUpdCall, g_tiltHooked ? "aktiv" : "NICHT installiert");
}

// render thread: which bodies, and the extra acceleration from your car's heading (directions are relative to you)
void TiltFrame() {
    uintptr_t me = game::PlayerCar();
    if (!g_tilt || !me || !g_tiltHooked) {
        g_tiltN = 0;
        return;
    }
    float g = util::ReadOr<float>(kGravityVal, 9.81f), f[3];
    if (!(g > 0.0f && g < 100.0f)) g = 9.81f;
    if (!game::Forward(me, f)) return;
    float len = std::sqrt(f[0] * f[0] + f[2] * f[2]);
    if (len < 1e-3f) return;
    float fw[3] = {f[0] / len, 0.0f, f[2] / len}, rg[3] = {fw[2], 0.0f, -fw[0]};  // right-hand vector as in PlaceRelative
    float want[3] = {0, -g, 0};
    switch (g_tilt) {
    case 1: want[0] = rg[0] * g, want[1] = 0, want[2] = rg[2] * g; break;
    case 2: want[0] = -rg[0] * g, want[1] = 0, want[2] = -rg[2] * g; break;
    case 3: want[0] = fw[0] * g, want[1] = 0, want[2] = fw[2] * g; break;
    case 4: want[0] = -fw[0] * g, want[1] = 0, want[2] = -fw[2] * g; break;
    case 5: want[1] = g; break;
    case 6: want[1] = 0; break;
    case 7: want[0] = rg[0] * g * 0.7071f, want[1] = -g * 0.7071f, want[2] = rg[2] * g * 0.7071f; break;
    }
    g_tiltAdd[0] = want[0], g_tiltAdd[1] = want[1] + g, g_tiltAdd[2] = want[2];
    int n = 0;
    for (int i = 0; i < game::kMaxCars && n < 24; ++i) {
        uintptr_t c = game::CarAt(i);
        if (!c || (g_tiltWho == 1 && c != me) || (g_tiltWho == 2 && c == me)) continue;
        uintptr_t b = game::Body(c);
        if (b) g_tiltBody[n++] = b;
    }
    g_tiltN = n;
    if (g_tiltWho != 2) replay::Note(replay::CH_GRAVITY);
}

// ------------------------------------------------------------------------------ tick logic
void CaptureOrig(uintptr_t car, bool log) {
    g_orig.car = car;
    g_orig.mass = util::ReadOr<float>(car + game::CAR_MASS, 0);
    g_orig.frontDF = util::ReadOr<float>(car + game::CAR_FRONT_DF, 0);
    g_orig.rearDF = util::ReadOr<float>(car + game::CAR_REAR_DF, 0);
    g_orig.rearSlide = util::ReadOr<float>(car + game::CAR_REARSLIDE, 0);
    g_orig.governor = util::ReadOr<float>(car + game::CAR_GOVERNOR, 0);
    g_orig.frontDrive = util::ReadOr<float>(car + game::CAR_FRONTDRIVE, 0);
    if (!log) return;
    util::Log("Spielerauto %08X: Masse %.0f, Abtrieb v/h %.3f/%.3f, Heck %.3f, Begrenzer %.1f, Front-Antrieb %.2f",
              (unsigned)car, g_orig.mass, g_orig.frontDF, g_orig.rearDF, g_orig.rearSlide, g_orig.governor,
              g_orig.frontDrive);
}

void WriteTuning(uintptr_t car, bool restore) {
    const CarOrig& o = g_orig;
    bool r = restore;
    g_lastMass = r ? o.mass : o.mass * g_tune.mass;
    util::Write<float>(car + game::CAR_MASS, g_lastMass);
    util::Write<float>(car + game::CAR_FRONT_DF, r ? o.frontDF : o.frontDF * g_tune.downforce);
    util::Write<float>(car + game::CAR_REAR_DF, r ? o.rearDF : o.rearDF * g_tune.downforce);
    util::Write<float>(car + game::CAR_REARSLIDE, (r || !g_tune.rearSlideOn) ? o.rearSlide : g_tune.rearSlide);
    util::Write<float>(car + game::CAR_GOVERNOR, (r || !g_tune.governorOff) ? o.governor : 0.0f);
}

float V3Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void V3Cross(const float a[3], const float b[3], float o[3]) {
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}
bool V3Norm(float v[3]) {
    float n = std::sqrt(V3Dot(v, v));
    if (n < 1e-5f) return false;
    v[0] /= n, v[1] /= n, v[2] /= n;
    return true;
}
// Rodrigues: v rotated by angle a around the unit axis k
void V3Rotate(const float v[3], const float k[3], float a, float o[3]) {
    float c = std::cos(a), s = std::sin(a), kv[3], d = V3Dot(k, v) * (1.0f - c);
    V3Cross(k, v, kv);
    for (int i = 0; i < 3; ++i) o[i] = v[i] * c + kv[i] * s + k[i] * d;
}

// Two wheels: only the roll part of the body's spin is steered (body+0x14, in turns per second - the
// game's angle helpers 0x5FF3D0/0x5FF3E0 take turns). Position and the rest of the physics stay untouched,
// so the car keeps driving; the wheels on the high side simply lift off.
void TwoWheelTick(uintptr_t car) {
    float pos[3], R[3], U[3], F[3], w[3];
    if (!game::CarFrame(car, game::CAMFRAME_RIGID, pos, R, U, F) || !game::GetAngularVelocity(car, w)) return;
    float ur[3] = {-F[1] * F[0], 1.0f - F[1] * F[1], -F[1] * F[2]}, xr[3];  // world up, perpendicular to F
    if (!V3Norm(ur)) return;
    V3Cross(ur, F, xr);
    float phi = std::atan2(-V3Dot(U, xr), V3Dot(U, ur));        // > 0: leaning left (rad)
    if (std::fabs(phi) > 1.75f) return;                          // on the roof or the side: leave it alone
    float target = (g_twoWheelSide == 0 ? 1.0f : -1.0f) * g_twoWheelDeg * 0.017453293f;
    float rate = (target - phi) * 5.0f;                          // rad/s, settles in about a quarter second
    if (rate > 2.5f) rate = 2.5f;
    if (rate < -2.5f) rate = -2.5f;
    float wf = V3Dot(w, F), want = rate / 6.2831853f;            // turns/s
    for (int i = 0; i < 3; ++i) w[i] += F[i] * (want - wf);
    game::SetAngularVelocity(car, w);
}

void SpinTick(uintptr_t car) {
    float pos[3], R[3], U[3], F[3];
    if (!game::CarFrame(car, game::CAMFRAME_RIGID, pos, R, U, F)) return;
    float rate = g_spinDeg / 360.0f, w[3] = {U[0] * rate, U[1] * rate, U[2] * rate};  // turns/s
    game::SetAngularVelocity(car, w);
}

// upright at the same spot, nose kept horizontal, set down on the road
bool Unflip(uintptr_t car) {
    float pos[3], R[3], U[3], F[3];
    if (!game::CarFrame(car, game::CAMFRAME_RIGID, pos, R, U, F)) return false;
    float f[3] = {F[0], 0.0f, F[2]};
    if (!V3Norm(f)) {
        f[0] = U[0], f[1] = 0.0f, f[2] = U[2];
        if (!V3Norm(f)) f[0] = 0.0f, f[2] = 1.0f;
    }
    const float up[3] = {0.0f, 1.0f, 0.0f};
    float r[3];
    V3Cross(up, f, r);
    game::CarSize cs;
    game::GetCarSize(car, cs);
    float gy;
    pos[1] = game::GroundHeight(pos, gy) && gy < pos[1] + 3.0f && gy > pos[1] - 6.0f ? gy + cs.cgHeight + 0.35f : pos[1] + 1.0f;
    return game::SetCarPose(car, pos, r, up, f, true);
}

// 180 ° on the spot, the speed carries on in the new direction
bool TurnAround(uintptr_t car) {
    float pos[3], R[3], U[3], F[3];
    uintptr_t b = game::Body(car);
    float v[3];
    if (!b || !util::Read(b + game::BODY_VEL, v) || !game::CarFrame(car, game::CAMFRAME_RIGID, pos, R, U, F)) return false;
    float nR[3] = {-R[0], -R[1], -R[2]}, nF[3] = {-F[0], -F[1], -F[2]};
    pos[1] += 0.05f;
    if (!game::SetCarPose(car, pos, nR, U, nF, false)) return false;
    float nv[3] = {-v[0], v[1], -v[2]}, w0[3] = {0, 0, 0};
    util::Write(b + game::BODY_VEL, nv);
    replay::Note(replay::CH_STUNT);
    game::SetAngularVelocity(car, w0);
    return true;
}

// ---- telemetry (pre-tick: 60 Hz sim time) ----
struct Telemetry {
    uintptr_t car = 0;
    bool havePrev = false;
    float prevV[3] = {0, 0, 0};
    float lat = 0, lon = 0, ver = 1;   // felt acceleration in g, car axes
    float peak = 0;
} g_tel;

void TelemetryTick(uintptr_t car) {
    uintptr_t b = car ? game::Body(car) : 0;
    float v[3], pos[3], R[3], U[3], F[3];
    if (!S.telemetry || !b || !util::Read(b + game::BODY_VEL, v) || !game::CarFrame(car, game::CAMFRAME_RIGID, pos, R, U, F)) {
        g_tel.havePrev = false;
        return;
    }
    if (car != g_tel.car) g_tel = Telemetry(), g_tel.car = car;
    if (g_tel.havePrev) {
        float g = game::GetGravity(), a[3];
        for (int i = 0; i < 3; ++i) a[i] = (v[i] - g_tel.prevV[i]) * 60.0f;
        a[1] += g;  // an accelerometer feels the road pushing up
        float lat = V3Dot(a, R) / 9.81f, lon = V3Dot(a, F) / 9.81f, ver = V3Dot(a, U) / 9.81f;
        if (std::fabs(lat) < 15.0f && std::fabs(lon) < 15.0f && std::fabs(ver) < 15.0f) {  // teleports / resets
            const float k = 0.18f;
            g_tel.lat += (lat - g_tel.lat) * k;
            g_tel.lon += (lon - g_tel.lon) * k;
            g_tel.ver += (ver - g_tel.ver) * k;
            float h = std::sqrt(g_tel.lat * g_tel.lat + g_tel.lon * g_tel.lon);
            if (h > g_tel.peak) g_tel.peak = h;
        }
    }
    for (int i = 0; i < 3; ++i) g_tel.prevV[i] = v[i];
    g_tel.havePrev = true;
}

void VehicleTick(uintptr_t car) {
    if (!car) return;
    if (car != g_orig.car) {
        CaptureOrig(car, true);
        g_tuneApplied = false;
    } else if (!g_tuneApplied) {
        CaptureOrig(car, false);  // keep the originals fresh while we are not touching the car
    } else if (util::ReadOr<float>(car + game::CAR_MASS, 0) != g_lastMass) {
        CaptureOrig(car, true);   // the game reloaded the car (restart / other model at the same address)
        g_tuneApplied = false;
    }
    if (g_tune.Active()) {
        WriteTuning(car, false);
        g_tuneApplied = true;
        replay::Note(replay::CH_TUNING);
    } else if (g_tuneApplied) {
        WriteTuning(car, true);
        g_tuneApplied = false;
    }

    if (g_boost && g_boostHeld) {
        uintptr_t b = game::Body(car);
        float v[3];
        if (b && util::Read(b + game::BODY_VEL, v)) {
            float sp = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (sp > 1.0f && sp < 150.0f) {
                float k = (sp + g_boostAccel / 60.0f) / sp;
                v[0] *= k; v[1] *= k; v[2] *= k;
                util::Write(b + game::BODY_VEL, v);
                replay::Note(replay::CH_BOOST);
            }
        }
    }
    if (g_cruise) {
        uintptr_t b = game::Body(car);
        float v[3];
        if (b && util::Read(b + game::BODY_VEL, v)) {
            float sp = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            float target = g_cruiseKmh / 3.6f;
            if (game::ForwardMps(car) > 1.0f && sp > 1.0f && sp < 150.0f && sp < target - 0.2f) {
                float add = g_cruiseAccel / 60.0f;
                if (add > target - sp) add = target - sp;
                float k = (sp + add) / sp;
                v[0] *= k; v[1] *= k; v[2] *= k;
                util::Write(b + game::BODY_VEL, v);
                replay::Note(replay::CH_CRUISE);
            }
            // braking hard (or a crash) switches it off, like a real cruise control
            float a = (sp - g_cruiseLastSp) * 60.0f;
            if (g_cruiseLastSp > 0.0f && a < -7.0f) {
                if (++g_cruiseBrakeTicks >= 8) {
                    g_cruise = false;
                    g_cruiseDropped = true;
                    util::Log("Tempomat aus: Verzögerung %.1f m/s²", a);
                }
            } else {
                g_cruiseBrakeTicks = 0;
            }
            g_cruiseLastSp = sp;
        }
    }
    if (g_noDamage && game::DamagePercent(car) > 0.0f) game::SetDamage(car, 0.0f);
    if (g_noDamage && game::FlatTyres(car)) game::RepairTyres(car, false);
    if (g_noDamage) game::ClearHarm(car);  // the smoke counts on its own, also with damage switched off
    if (g_twoWheels) TwoWheelTick(car);
    if (g_spin) SpinTick(car);
}

void ChaseTick() {
    for (int i = 0; i < 2; ++i) {
        game::Chase c = game::GetChase(i);
        if (c.phase != 1 && c.phase != 2) continue;
        if (g_levelLock >= 1 && g_levelLock <= 5 && c.level != g_levelLock) util::Write<int>(c.addr + game::CH_LEVEL, g_levelLock);
        if (c.phase == 2 && g_endlessChase && c.total > 0) util::Write<int>(c.addr + game::CH_REMAIN, c.total);
        if (c.phase == 2 && g_noHold && c.hold != 0) util::Write<int>(c.addr + game::CH_HOLD, 0);
    }
}

void RequestChaseResult(int result) {
    for (int i = 0; i < 2; ++i) {
        game::Chase c = game::GetChase(i);
        if (c.phase == 2) util::Write<int>(c.addr + game::CH_RESULTREQ, result);
    }
}

void Jump(uintptr_t car) {
    uintptr_t b = game::Body(car);
    float v[3];
    if (b && util::Read(b + game::BODY_VEL, v)) {
        v[1] += g_jumpSpeed;
        util::Write(b + game::BODY_VEL, v);
        replay::Note(replay::CH_JUMP);
    }
}

// ------------------------------------------------------------------------------ other cars
enum Group { G_COPS, G_RACERS, G_TRAFFIC, G_ALL };

// Models 24+ in Cars\cars.ini are the traffic cars (sedan, bus, taxi, ...).
bool IsTraffic(int i) { return game::CarModel(i) >= 24; }

bool InGroup(int i, Group g) {
    if (i == game::PlayerIndex() || !game::CarAt(i)) return false;
    switch (g) {
    case G_COPS: return game::CarIsCop(i);
    case G_RACERS: return !game::CarIsCop(i) && !IsTraffic(i);
    case G_TRAFFIC: return !game::CarIsCop(i) && IsTraffic(i);
    default: return true;
    }
}

bool AnyInGroup(Group g) {
    for (int i = 0; i < game::kMaxCars; ++i)
        if (InGroup(i, g)) return true;
    return false;
}

float Rand(float a, float b) { return a + (b - a) * (float)(rand() % 10000) / 10000.0f; }

void Launch(uintptr_t car) { game::AddVelocity(car, Rand(-6, 6), Rand(18, 26), Rand(-6, 6)); }

void Stop(uintptr_t car) { game::CarResetDynamics(car); }

void Freeze(int i, bool on) {
    uintptr_t car = game::CarAt(i);
    if (on && car && game::GetPlacement(car, g_frozenAt[i])) {
        g_frozenMask |= 1u << i;
        Stop(car);
    } else {
        g_frozenMask &= ~(1u << i);
    }
}

game::WarpResult g_lastWarp = game::WARP_OK;

// Places car next to `ref` along ref's forward axis (negative = behind) with ref's orientation and speed.
bool PlaceRelative(uintptr_t car, uintptr_t ref, float ahead, float side) {
    game::Placement p;
    float f[3], v[3] = {0, 0, 0};
    if (!car || !ref || !game::GetPlacement(ref, p) || !game::Forward(ref, f)) return false;
    float rgt[3] = {f[2], 0.0f, -f[0]};  // horizontal right-hand vector (y up)
    for (int k = 0; k < 3; ++k) p.pos[k] += f[k] * ahead + rgt[k] * side;
    uintptr_t rb = game::Body(ref), cb = game::Body(car);
    if (rb) util::Read(rb + game::BODY_VEL, v);
    int i = -1;
    for (int k = 0; k < game::kMaxCars; ++k)
        if (game::CarAt(k) == car) i = k;
    game::WarpResult r = game::WarpCar(car, p, car == game::PlayerCar(), -1, 1.0f);
    if (r != game::WARP_OK) {
        g_lastWarp = r;
        return false;
    }
    if (i >= 0 && (g_frozenMask & (1u << i))) game::GetPlacement(car, g_frozenAt[i]);  // keep frozen cars frozen at the new spot
    if (cb) util::Write(cb + game::BODY_VEL, v);
    replay::Note(replay::CH_TELEPORT);
    return true;
}

const char* WarpText(game::WarpResult r) {
    switch (r) {
    case game::WARP_OK: return L("Teleportiert", "Teleported");
    case game::WARP_BUSY: return L("Strecke lädt gerade - gleich nochmal", "Track is still loading - try again");
    case game::WARP_NOROAD: return L("Dort ist keine Straße", "No road there");
    case game::WARP_SPLIT: return L("Im Splitscreen nur in der Nähe möglich", "Split screen: only nearby");
    default: return L("Ging nicht", "Failed");
    }
}

extern uint32_t g_removedMask;
bool RemoveCar(int i, bool remove);

// ---- all cars to me, in a formation (PlaceRelative: your heading and speed)
int g_formGroup = 1, g_formShape = 0;
int PlaceFormation(Group g, int shape) {
    uintptr_t me = game::PlayerCar();
    if (!me) return 0;
    int idx[game::kMaxCars], n = 0;
    for (int i = 0; i < game::kMaxCars; ++i)
        if (InGroup(i, g)) idx[n++] = i;
    int ok = 0;
    for (int k = 0; k < n; ++k) {
        float ahead = 0.0f, side = 0.0f, sgn = (k % 2) ? 1.0f : -1.0f;
        int row = k / 2;
        switch (shape) {
        case 0: ahead = -14.0f - 10.0f * k; break;                                  // column behind me
        case 1: ahead = -14.0f - 9.0f * row, side = 2.6f * sgn; break;               // grid behind me
        case 2: ahead = 0.0f, side = sgn * (4.5f + 4.5f * row); break;               // line abreast
        case 3: ahead = 18.0f + 8.0f * row, side = sgn * (3.0f + 3.5f * row); break; // arrow ahead
        default: {                                                                   // ring around me
            float r = (std::max)(14.0f, 3.2f * n), a = 6.2831853f * (k + 0.5f) / (float)n;
            ahead = r * std::cos(a), side = r * std::sin(a);
            break;
        }
        }
        if (PlaceRelative(game::CarAt(idx[k]), me, ahead, side)) ++ok;
    }
    return ok;
}

void FormationSection(Menu& m) {
    m.Section(L("FORMATION", "FORMATION"));
    const char* groups[] = {"Cops", L("Gegner", "Racers"), L("Verkehr", "Traffic"), L("alle", "all")};
    m.List(L("Wer", "Who"), g_formGroup, groups, 4);
    const char* shapes[] = {L("Kolonne hinter mir", "column behind me"), L("Startaufstellung hinter mir", "grid behind me"),
                            L("Reihe neben mir", "line abreast"), L("Pfeil vor mir", "arrow ahead of me"), L("Kreis um mich", "ring around me")};
    m.List(L("Form", "Shape"), g_formShape, shapes, 5);
    if (m.Action(L("Alle zu mir", "All to me"),
                 L("Setzt die Autos in der Form um dich herum - mit deiner Richtung und deinem Tempo. Was neben der Straße landen würde, bleibt, wo es ist.",
                   "Places the cars around you in that shape - with your heading and speed. Anything that would end up off the road stays where it is.")))
        m.Notify(L("%d Autos zu dir gesetzt", "%d cars placed around you"), PlaceFormation((Group)g_formGroup, g_formShape));
}

int ForGroup(Group g, void (*fn)(int i, uintptr_t car)) {
    int n = 0;
    for (int i = 0; i < game::kMaxCars; ++i)
        if (InGroup(i, g)) {
            fn(i, game::CarAt(i));
            ++n;
        }
    return n;
}

float Distance(uintptr_t a, uintptr_t b) {
    float pa[3], pb[3];
    if (!game::CarPos(a, pa) || !game::CarPos(b, pb)) return -1.0f;
    float d[3] = {pa[0] - pb[0], pa[1] - pb[1], pa[2] - pb[2]};
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

std::string CarLabel(int i) {
    const char* name = game::ModelName(game::CarModel(i));
    std::string kind = i == game::PlayerIndex() ? L("Du", "You")
                       : game::CarIsCop(i)       ? "Cop"
                       : IsTraffic(i)            ? L("Verkehr", "Traffic")
                                                 : L("Gegner", "Racer");
    return name ? kind + " · " + name : kind + F(" #%d", i);
}

bool Grounded(uintptr_t car) {
    for (int w = 0; w < 4; ++w)
        if (util::ReadOr<uint8_t>(car + 0x79C + w * 0x128 + 0x100, 0)) return true;  // wheel contact byte (physics report)
    return false;
}

int BitCount(uint32_t v) {
    int n = 0;
    for (; v; v &= v - 1) ++n;
    return n;
}

Group ClampGroup(int g) { return (Group)(g >= 0 && g <= 3 ? g : 3); }

// Orbit: every captured car gets the velocity that keeps it on a circle around you (your velocity + the circle's
// tangent + a pull onto its spot). Only the horizontal part is set, gravity and the ground keep doing their job.
void OrbitTick(uintptr_t player) {
    if (!g_orbit) {
        g_orbitMask = 0;
        return;
    }
    float pp[3], pv[3] = {};
    uintptr_t pb = game::Body(player);
    if (!game::CarPos(player, pp) || !pb) return;
    util::Read(pb + game::BODY_VEL, pv);
    Group g = ClampGroup(g_orbitTarget);
    int ids[game::kMaxCars], n = 0;
    for (int i = 0; i < game::kMaxCars; ++i) {
        uintptr_t car = game::CarAt(i);
        float cp[3];
        if (!InGroup(i, g) || (g_frozenMask & (1u << i)) || !game::CarActive(car) || !game::CarPos(car, cp)) {
            g_orbitMask &= ~(1u << i);
            continue;
        }
        float dx = cp[0] - pp[0], dz = cp[2] - pp[2], d = std::sqrt(dx * dx + dz * dz);
        bool held = (g_orbitMask & (1u << i)) != 0;
        if (std::fabs(cp[1] - pp[1]) > 25.0f || d > (held ? 250.0f : g_orbitRadius + 60.0f)) {
            g_orbitMask &= ~(1u << i);
            continue;
        }
        g_orbitMask |= 1u << i;
        ids[n++] = i;
    }
    g_orbitPhase += g_orbitSpeed / 60.0f;
    if (g_orbitPhase > 6.2831853f) g_orbitPhase -= 6.2831853f;
    for (int k = 0; k < n; ++k) {
        uintptr_t car = game::CarAt(ids[k]), b = game::Body(car);
        float cp[3], cv[3];
        if (!b || !game::CarPos(car, cp) || !util::Read(b + game::BODY_VEL, cv)) continue;
        float th = g_orbitPhase + 6.2831853f * k / n;
        float tx = pp[0] + std::sin(th) * g_orbitRadius, tz = pp[2] + std::cos(th) * g_orbitRadius;
        float tan = g_orbitRadius * g_orbitSpeed;
        float cx = (tx - cp[0]) * 2.5f, cz = (tz - cp[2]) * 2.5f, cl = std::sqrt(cx * cx + cz * cz);
        if (cl > 35.0f) cx *= 35.0f / cl, cz *= 35.0f / cl;
        float v[3] = {pv[0] + std::cos(th) * tan + cx, cv[1], pv[2] - std::sin(th) * tan + cz};
        util::Write(b + game::BODY_VEL, v);
    }
    if (n) replay::Note(replay::CH_STUNT);
}

// Bounce: a car that has been on the ground for a moment gets a kick upwards
void BounceTick(uintptr_t player) {
    static uint8_t ground[game::kMaxCars];
    if (!g_bounce) return;
    Group g = ClampGroup(g_bounceTarget);
    for (int i = 0; i < game::kMaxCars; ++i) {
        uintptr_t car = game::CarAt(i);
        bool mine = car && car == player;
        if (!car || (!mine && !InGroup(i, g)) || (mine && !g_bounceMe) || (g_frozenMask & (1u << i)) || !game::CarActive(car)) {
            ground[i] = 0;
            continue;
        }
        if (!Grounded(car)) {
            ground[i] = 0;
            continue;
        }
        if (++ground[i] < 18 + (i * 7) % 12) continue;  // ~0.3-0.5 s on the ground, staggered per car
        ground[i] = 0;
        game::AddVelocity(car, 0.0f, g_bounceVy, 0.0f);
        replay::Note(replay::CH_JUMP);
    }
}

// Random flats: every few seconds one car of the group loses a tyre (the game's own puncture + sound)
void FlatsTick(uintptr_t player) {
    static int wait = 0;
    if (!g_flats) {
        wait = 0;
        return;
    }
    if (++wait < (int)(g_flatsEvery * 60.0f)) return;
    wait = 0;
    Group g = ClampGroup(g_flatsTarget);
    int ids[game::kMaxCars], n = 0;
    for (int i = 0; i < game::kMaxCars; ++i) {
        uintptr_t car = game::CarAt(i);
        bool mine = car && car == player;
        if (!car || !game::CarActive(car) || game::FlatTyres(car) == 0xF) continue;
        if (mine ? g_flatsMe : InGroup(i, g)) ids[n++] = i;
    }
    if (!n) return;
    uintptr_t car = game::CarAt(ids[rand() % n]);
    unsigned flat = game::FlatTyres(car);
    for (int tries = 0; tries < 8; ++tries) {
        int w = rand() % 4;
        if (!(flat & (1u << w))) {
            game::PunctureTyres(car, 1u << w);
            break;
        }
    }
}

// ---- timestop: every other car is held where it is, you drive on; on release they continue with their old speed
bool g_timestop = false;
uint32_t g_tsMask = 0;
float g_tsVel[game::kMaxCars][3], g_tsAng[game::kMaxCars][3];
uintptr_t g_tsMe = 0;

void TimestopSet(bool on) {
    if (on && !g_timestop) {
        g_tsMask = 0, g_tsMe = game::PlayerCar();
        for (int i = 0; i < game::kMaxCars; ++i) {
            if (!InGroup(i, G_ALL) || (g_frozenMask & (1u << i))) continue;  // already held by the user: stays theirs
            uintptr_t b = game::Body(game::CarAt(i));
            float z[3] = {0, 0, 0};
            if (!b || !util::Read(b + game::BODY_VEL, g_tsVel[i])) memcpy(g_tsVel[i], z, sizeof z);
            if (!b || !util::Read(b + game::BODY_ANGVEL, g_tsAng[i])) memcpy(g_tsAng[i], z, sizeof z);
            Freeze(i, true);
            if (g_frozenMask & (1u << i)) g_tsMask |= 1u << i;
        }
    } else if (!on && g_timestop) {
        for (int i = 0; i < game::kMaxCars; ++i) {
            if (!(g_tsMask & (1u << i))) continue;
            Freeze(i, false);
            uintptr_t b = game::Body(game::CarAt(i));
            if (b) util::Write(b + game::BODY_VEL, g_tsVel[i]), util::Write(b + game::BODY_ANGVEL, g_tsAng[i]);
        }
        g_tsMask = 0;
    }
    g_timestop = on;
}

void TimestopFrame() {
    if (g_timestop && game::PlayerCar() != g_tsMe) g_timestop = false, g_tsMask = 0;  // a new race: nothing to release
}

void RemovedTick();
void OtherCarsTick(uintptr_t player) {
    RemovedTick();
    for (int i = 0; i < game::kMaxCars; ++i) {
        if (!(g_frozenMask & (1u << i))) continue;
        uintptr_t car = game::CarAt(i);
        if (car) game::SetPlacement(car, g_frozenAt[i], 0.0f);
        else g_frozenMask &= ~(1u << i);
    }
    if (player) {
        OrbitTick(player);
        BounceTick(player);
        FlatsTick(player);
    }
    if (!g_field || !player || g_fieldPower == 0.0f) return;
    float pp[3];
    if (!game::CarPos(player, pp)) return;
    Group g = (Group)(g_fieldTarget >= 0 && g_fieldTarget <= 3 ? g_fieldTarget : 3);
    for (int i = 0; i < game::kMaxCars; ++i) {
        if (!InGroup(i, g) || (g_frozenMask & (1u << i))) continue;
        uintptr_t car = game::CarAt(i);
        float cp[3];
        if (!game::CarPos(car, cp)) continue;
        float dx = cp[0] - pp[0], dz = cp[2] - pp[2];
        float d = std::sqrt(dx * dx + dz * dz);
        if (d < 0.5f || d > g_fieldRadius || std::fabs(cp[1] - pp[1]) > g_fieldRadius) continue;
        if (g_fieldPower < 0.0f && d < 7.0f) continue;  // magnet: do not glue them onto us
        float a = g_fieldPower * (1.0f - d / g_fieldRadius) / 60.0f;  // m/s per tick
        game::AddVelocity(car, dx / d * a, g_fieldPower > 0 ? a * 0.15f : 0.0f, dz / d * a);
    }
}

// Spectating has two halves: GameRules+0xCC is what HUD, sound and the paint reflection follow (0x41C510),
// the camera director keeps its own target and is re-targeted with CameraDirector::SetTarget (0x40D1B0).
// Traffic cars get the camera only - the HUD path needs a racer entity and crashed on them.
// The track streaming follows the camera (director +0x120), so while watching a far car the player's own car
// has no road under it; coming back the window must be moved back at once (the game only steps one compartment).
void ResyncToPlayer() {
    uintptr_t me = game::PlayerCar();
    float pos[3];
    if (!me || !game::CarPos(me, pos)) return;
    game::StreamResult r = game::ResyncStreaming(pos);
    if (r == game::STREAM_MOVED) util::Log("Streaming zurueck beim Spieler");
    else if (r == game::STREAM_FAIL) util::Log("Streaming: Spielerposition auf keinem Abschnitt gefunden");
}

void StopSpectating() {
    if (g_spectate < 0) return;
    if (g_viewOrig >= 0) game::SetViewCar(g_viewOrig);
    game::CameraFollow(game::PlayerCar());
    g_spectate = -1;
    ResyncToPlayer();
}

bool Spectate(int i) {
    uintptr_t car = game::CarAt(i);
    if (!car || i == g_spectate) return false;
    if (i == game::PlayerIndex()) {
        StopSpectating();
        return true;
    }
    if (!game::CarActive(car)) return false;  // despawned traffic, cops not in the game yet
    if (g_spectate < 0) g_viewOrig = game::ViewCar();
    if (!IsTraffic(i)) game::SetViewCar(i);
    else if (g_viewOrig >= 0) game::SetViewCar(g_viewOrig);
    if (!game::CameraFollow(car)) return false;
    g_spectate = i;
    float pos[3];
    if (game::CarPos(car, pos)) game::ResyncStreaming(pos);
    return true;
}

// Per frame: the spectated car vanished -> camera back; the camera target left the loaded window
// (oncoming traffic, a jump) -> move the window; the player has no road under him (stuck in the
// endless auto reset after a camera jump or a far teleport) -> move the window back to him.
void StreamingGuard(uintptr_t me, double now) {
    static int badFrames = 0;
    static double backoff = 0.0;
    float pos[3];
    bool need = false;
    if (g_spectate >= 0) {
        uintptr_t tgt = game::CarAt(g_spectate);
        if (!tgt || !game::CarActive(tgt)) {
            util::Log("Zuschauen: Auto %d ist verschwunden - Kamera zurueck", g_spectate);
            StopSpectating();
            g_menu.Notify(L("Auto ist verschwunden - Kamera zurück bei dir", "Car vanished - camera back on you"));
            badFrames = 0;
            return;
        }
        need = game::CarPos(tgt, pos) && !game::InStreamWindow(pos);
    } else {
        need = !game::HasGround(me) && game::CarPos(me, pos) && !game::InStreamWindow(pos);
    }
    if (!need) {
        badFrames = 0;
        return;
    }
    if (++badFrames < 20 || now < backoff) return;
    badFrames = 0;
    switch (game::ResyncStreaming(pos)) {
    case game::STREAM_MOVED: util::Log("Streaming-Waechter: Fenster nachgezogen (%s)", g_spectate >= 0 ? "Zuschauen" : "Spieler"); break;
    case game::STREAM_FAIL: backoff = now + 5.0; break;
    default: break;
    }
}

// ------------------------------------------------------------------------------ pages
void VehiclePage(Menu& m);
void OtherCarsPage(Menu& m);
bool IsParked(uintptr_t car);
void CarPage(Menu& m);
void GaragePage(Menu& m);
void TuningPage(Menu& m);
void CopsPage(Menu& m);
void CopParamsPage(Menu& m);
void TeleportPage(Menu& m);
void CameraPage(Menu& m);
void ProfilePage(Menu& m);
void DevPage(Menu& m);
void WeatherPage(Menu& m);
void TimePage(Menu& m);
void GraphicsPage(Menu& m);
void Overlay3DPage(Menu& m);
void TrafficItems(Menu& m);
void VehicleLightsSection(Menu& m);
void AudioPage(Menu& m);
void RacePage(Menu& m);
void DevFlagsPage(Menu& m);
void SettingsPage(Menu& m);
void DiagPage(Menu& m);
void CinemaPage(Menu& m);
void ReplayPage(Menu& m);

void MainPage(Menu& m) {
    m.Title(L("HAUPTMENÜ", "MAIN MENU"));
    if (!game::Ok())
        m.Info(L("Spielversion", "Game version"), L("unbekannt", "unknown"),
               L("Diese NFSHP2.exe ist nicht der analysierte Build (21.11.2002). Spielfunktionen sind aus Sicherheitsgründen gesperrt.",
                 "This NFSHP2.exe is not the analysed build (2002-11-21). Game features are disabled for safety."));
    m.Sub(L("Fahrzeug", "Vehicle"), VehiclePage, L("Reparieren, Autopilot, Boost, Stunts, Lichter, Reifen, Physik & Tuning.", "Repair, autopilot, boost, stunts, lights, tyres, physics & tuning."));
    m.Sub("Garage", GaragePage, L("Auto und Lackierung fürs nächste Rennen - auch für Cops und Gegner.", "Car and paint for the next race - for cops and racers too."));
    m.Sub(L("Kamera & Foto", "Camera & Photo"), CameraPage, L("Fotomodus, Freecam, Kino-Kamera, Kamera am Auto, Kamerafahrten, Zuschauen.", "Photo mode, freecam, cinema camera, car cameras, camera paths, spectating."));
    m.Sub("Replay", ReplayPage, L("Das laufende Rennen ansehen, Replay automatisch nach dem Rennen, Pause und Tempo.", "Watch the current race, automatic replay after the race, pause and speed."));
    m.Sub(L("Rennen", "Race"), RacePage, L("Neustart, Sofort-Sieg, Runden, Free Roam, Gegner-KI, Chaos-Modus.", "Restart, instant win, laps, free roam, opponent AI, chaos mode."));
    m.Sub(L("Polizei & Verfolgung", "Police & Pursuit"), CopsPage, L("Cops, Sperren und Hubschrauber rufen, unverhaftbar sein, Verfolgungen steuern.", "Call cops, roadblocks and helicopters, be unbustable, control pursuits."));
    m.Sub(L("Andere Autos", "Other Cars"), OtherCarsPage, L("Cops, Gegner und Verkehr: wegschleudern, festhalten, herholen, Formationen, jedes Auto einzeln.", "Cops, racers and traffic: launch, hold, fetch, formations, every car on its own."));
    m.Sub("Teleport", TeleportPage, L("Wegpunkte, Checkpoint, Startlinie, Führender, nächster Cop, Koordinaten.", "Waypoints, checkpoint, start line, leader, nearest cop, coordinates."));
    m.Sub(L("Wetter & Tageszeit", "Weather & Time of Day"), WeatherPage, L("Fertige Stimmungen, Tageszeit, Regen, Schnee, Gewitter, Nebel, Licht und Sonne.", "Ready-made moods, time of day, rain, snow, thunderstorm, fog, light and sun."));
    m.Sub(L("Zeit & Schwerkraft", "Time & Gravity"), TimePage, L("Zeitlupe, Zeitstopp, Bullet-Time, Schwerkraft.", "Slow motion, time stop, bullet time, gravity."));
    m.Sub(L("Grafik & Effekte", "Graphics & Effects"), GraphicsPage, L("Detailstufe und Sichtbarkeit der Autos, Himmel, Streckenlichter, Bremsspuren, Partikel.", "Car detail and visibility, sky, track lights, skid marks, particles."));
    m.Sub(L("Audio & Musik", "Audio & Music"), AudioPage, L("Titel wählen, Lautstärke, Motorsound, Polizeifunk, Sprach-Jukebox.", "Pick tracks, volume, engine sound, police radio, speech jukebox."));
    m.Sub(L("Profil", "Profile"), ProfilePage, L("NFS-Punkte, Autos und Strecken freischalten, Sicherungen.", "NFS points, unlock cars and tracks, backups."));
    m.Sub(L("Einstellungen", "Settings"), SettingsPage, L("Sprache, Aussehen, Anzeigen, Controller, Tasten.", "Language, look, panels, controller, keys."));
    m.Sub(L("Entwickler", "Developer"), DevPage, L("Linien in der 3D-Welt, versteckte Schalter des Spiels, Live-Diagnose.", "Lines in the 3D world, the game's hidden switches, live diagnostics."));
}

void VehiclePage(Menu& m) {
    m.Title(L("FAHRZEUG", "VEHICLE"));
    uintptr_t car = game::PlayerCar();
    if (car) {
        float dmg = game::DamagePercent(car);
        m.Info(L("Tempo / Schaden", "Speed / Damage"),
               F("%.0f %s  ·  %s", ToUnit(game::SpeedMps(car)), Unit(), dmg >= 0 ? F("%.0f %%", dmg).c_str() : "-").c_str());
    } else {
        m.Info("Status", L("kein Rennen aktiv", "no race running"), L("Die Fahrzeugfunktionen wirken nur während eines Rennens.", "Vehicle features only work during a race."));
    }
    if (m.Action(L("Reparieren", "Repair"), L("Setzt alle Schäden zurück, repariert platte Reifen und stellt den Motorqualm ab.",
                                             "Resets all damage, fixes flat tyres and stops the engine smoke."))) {
        bool ok = game::SetDamage(car, 0.0f);
        game::RepairTyres(car);
        m.Notify(ok ? L("Auto repariert", "Car repaired") : L("Schadensmodell nicht aktiv", "Damage model not active"));
    }
    m.Toggle(L("Unzerstörbar", "Indestructible"), g_noDamage, L("Repariert das Auto automatisch, sobald es Schaden nimmt. Der Motor qualmt nicht und Nagelbänder tun den Reifen nichts.", "Repairs the car automatically as soon as it takes damage. The engine does not smoke and spike strips do nothing to the tyres."));
    if (m.Action(L("Auf die Straße setzen", "Put back on road"),
                 L("Die Reset-Funktion des Spiels, nur ohne die Sperre während einer Verfolgung.",
                   "The game's own reset, without the pursuit lockout."))) {
        bool ok = game::CarReset(car, 15.65f);
        m.Notify(ok ? L("Zurück auf der Straße", "Back on the road")
                    : L("Reset gerade nicht möglich (erste 10 s oder Reset läuft)", "Reset not possible right now (first 10 s or reset running)"));
    }
    m.Sub(L("Physik & Tuning", "Physics & Tuning"), TuningPage, L("Motor, Getriebe, Antrieb, Reifen, Lenkung, Bremsen, Geist - live und jederzeit rückgängig.", "Engine, gearbox, drive, tyres, steering, brakes, ghost - live and always undoable."), phys::Active() || g_tune.Active() ? L("aktiv", "active") : nullptr);

    m.Section("AUTOPILOT");
    if (!ap::Installed()) {
        m.Info("Autopilot", L("nicht verfügbar (siehe Log)", "not available (see log)"));
    } else {
        if (m.Toggle(F(L("Autopilot (%s)", "Autopilot (%s)"), KeyName(S.apVk).c_str()).c_str(), ap::cfg.on,
                     L("Dein Auto fährt selbst die Strecke ab: hält das Wunschtempo, bremst vor Kurven, weicht Verkehr aus (die KI-Funktionen des Spiels) und richtet sich nach Unfällen wieder aus. Läuft weiter, während du mit der Freecam filmst. Pad: RB + Steuerkreuz hoch.",
                       "Your car drives the track by itself: holds the set speed, brakes before corners, avoids traffic (the game's own AI functions) and recovers after crashes. Keeps going while you film with the freecam. Pad: RB + D-pad up.")) &&
            ap::cfg.on)
            g_cruise = false;
        float shown = ToUnit(ap::cfg.kmh / 3.6f);
        if (m.Float(L("Tempo", "Speed"), shown, S.kmh ? 20.0f : 12.0f, S.kmh ? 350.0f : 220.0f, S.kmh ? 10.0f : 5.0f, S.kmh ? "%.0f km/h" : "%.0f mph",
                    L("Höchsttempo. In Kurven und vor dem Ende der Straße fährt er langsamer.", "Top speed. It slows down for corners and before the end of the road.")))
            ap::cfg.kmh = S.kmh ? shown : shown * 1.609344f;
        static const char* const kStyleDe[] = {"gemütlich", "Kino", "sportlich"};
        static const char* const kStyleEn[] = {"relaxed", "cinematic", "sporty"};
        m.List(L("Fahrstil", "Style"), ap::cfg.style, S.lang == 1 ? kStyleDe : kStyleEn, ap::STYLE_COUNT,
               L("Gemütlich: Straßenmitte, früh und sanft bremsen. Kino: leicht auf der Ideallinie, ruhige Lenkung. Sportlich: Kurventempo wie die Renn-KI, Ideallinie, spät bremsen.",
                 "Relaxed: middle of the road, brakes early and gently. Cinematic: a little towards the racing line, calm steering. Sporty: corner speeds like the race AI, racing line, late braking."));
        m.Toggle(L("Ausweichen", "Avoid traffic"), ap::cfg.avoid,
                 L("Die Ausweich-Logik des Spiels lenkt um Autos herum und bremst hinter ihnen.", "The game's own avoidance steers around cars and slows down behind them."));
        static const char* const kEndDe[] = {"anhalten", "zurück zum Start"};
        static const char* const kEndEn[] = {"stop", "back to the start"};
        m.List(L("Am Streckenende", "At the end of the road"), ap::cfg.atEnd, S.lang == 1 ? kEndDe : kEndEn, 2,
               L("Nur Sprintstrecken mit Free Roam: dort geht es hinter dem Ziel nur noch bis zu einer Mauer. Er bremst vorher ab und hält an oder springt zurück an den Start.",
                 "Sprint tracks with free roam only: past the finish the road just runs into a wall. It slows down before and stops or jumps back to the start."));
        ap::Status st = ap::GetStatus();
        if (ap::cfg.on)
            m.Info(L("Zustand", "State"),
                   F("%s · %.0f/%.0f %s%s", ap::StateName(st.state, S.lang == 1), ToUnit(st.forward > 0 ? st.forward : 0), ToUnit(st.planned), Unit(),
                     st.avoiding ? L(" · weicht aus", " · avoiding") : "").c_str(),
                   F(L("Lenkung %d, Gas %d, Bremse %d, Vorschau %.0f m, Ausrichtung %.2f, Resets %d", "Steering %d, throttle %d, brake %d, preview %.0f m, alignment %.2f, resets %d"),
                     st.steer, st.throttle, st.brake, st.preview, st.align, st.resets).c_str());
    }

    m.Section(L("TEMPOMAT", "CRUISE CONTROL"));
    if (m.Toggle(L("Tempomat", "Cruise control"), g_cruise,
                 L("Hält dein Tempo: schiebt das Auto bis zur eingestellten Geschwindigkeit an, bremst aber nie. Beim Einschalten wird dein aktuelles Tempo übernommen. Starkes Bremsen schaltet ihn aus.",
                   "Holds your speed: pushes the car up to the set speed but never brakes. Switching on takes your current speed. Braking hard switches it off.")) && g_cruise) {
        float kmh = game::SpeedMps(car) * 3.6f;
        if (kmh > 20.0f) g_cruiseKmh = kmh;
        g_cruiseLastSp = 0.0f;
        g_cruiseBrakeTicks = 0;
    }
    m.Float(L("Wunschtempo", "Set speed"), g_cruiseKmh, 20.0f, 400.0f, 10.0f, "%.0f km/h");
    m.Float(L("Max. Schub", "Max push"), g_cruiseAccel, 1.0f, 20.0f, 1.0f, "%.0f m/s²",
            L("Wie stark der Tempomat höchstens nachschiebt. Klein = sanft, groß = fast wie Boost.", "How hard it pushes at most. Small = gentle, big = almost like boost."));

    m.Section(L("BOOST & SPRUNG", "BOOST & JUMP"));
    m.Toggle(L("Boost aktiv", "Boost enabled"), g_boost,
             F(L("Halte %s für zusätzlichen Schub in Fahrtrichtung.", "Hold %s for extra thrust in driving direction."), KeyName(S.boostVk).c_str()).c_str());
    m.Float(L("Boost-Stärke", "Boost strength"), g_boostAccel, 2.0f, 60.0f, 1.0f, "%.0f m/s²",
            L("Zusätzliche Beschleunigung. 10 m/s² sind etwa 1 g.", "Extra acceleration. 10 m/s² is about 1 g."));
    m.Toggle(L("Sprung aktiv", "Jump enabled"), g_jump,
             F(L("Drücke %s zum Springen - auch in der Luft.", "Press %s to jump - works in mid-air too."), KeyName(S.jumpVk).c_str()).c_str());
    m.Float(L("Sprungkraft", "Jump power"), g_jumpSpeed, 2.0f, 60.0f, 1.0f, "%.0f m/s", L("Geschwindigkeit nach oben pro Sprung.", "Upward speed added per jump."));

    m.Section("STUNTS");
    if (m.Action(L("Fahrzeug sofort stoppen", "Stop vehicle"), L("Setzt das Tempo über Car::SetSpeed auf 0.", "Sets the speed to 0 via Car::SetSpeed."))) {
        game::CarSetSpeed(car, 0.0f);
        m.Notify(L("Gestoppt", "Stopped"));
    }
    if (m.Action(L("Katapult-Start (+90 km/h)", "Launch (+56 mph)"),
                 L("Erhöht das Tempo schlagartig um 25 m/s. Ein Tempolimit (SpeedGovernor) begrenzt das.", "Adds 25 m/s instantly. A speed governor still caps it."))) {
        game::CarSetSpeed(car, game::SpeedMps(car) + 25.0f);
        m.Notify(L("Katapult!", "Launch!"));
    }
    if (m.Action(L("Aufrichten", "Flip upright"),
                 L("Stellt das Auto an derselben Stelle wieder auf die Räder, Nase in die alte Richtung. Anders als 'Auf die Straße setzen' ohne Sprung zurück auf die Strecke.",
                   "Puts the car back on its wheels at the same spot, nose in the old direction. Unlike 'Put back on road' it does not move you back onto the track.")))
        m.Notify(car && Unflip(car) ? L("Aufgerichtet", "Flipped upright") : L("Ging nicht", "Did not work"));
    if (m.Action(L("Wenden (180°)", "Turn around (180°)"),
                 L("Dreht das Auto auf der Stelle um und behält das Tempo - du fährst sofort in die Gegenrichtung.",
                   "Turns the car around on the spot and keeps the speed - you instantly drive the other way.")))
        m.Notify(car && TurnAround(car) ? L("Gewendet", "Turned around") : L("Ging nicht", "Did not work"));
    m.Toggle(L("Auf zwei Rädern", "Two wheels"), g_twoWheels,
             L("Kippt das Auto auf eine Seite und hält es dort, solange der Schalter an ist. Lenken und Gas gehen normal. Aus = es fällt zurück auf vier Räder.",
               "Tips the car onto one side and holds it there while this is on. Steering and throttle work as usual. Off = it drops back onto four wheels."));
    static const char* const kSides[] = {"links", "rechts"};
    static const char* const kSidesEn[] = {"left", "right"};
    m.List(L("Seite am Boden", "Side on the ground"), g_twoWheelSide, S.lang == 1 ? kSides : kSidesEn, 2);
    m.Float(L("Neigung", "Tilt"), g_twoWheelDeg, 15.0f, 75.0f, 1.0f, "%.0f°", L("Wie weit das Auto kippt. Um 35-45° sieht es echt aus.", "How far the car tips. Around 35-45° looks real."));
    m.Toggle(L("Pirouette", "Pirouette"), g_spin,
             L("Dreht das Auto um die eigene Hochachse, solange der Schalter an ist. Im Stand dreht es auf der Stelle, in Fahrt wird es zur 360°-Drehung.",
               "Spins the car around its own vertical axis while this is on. Standing still it turns on the spot, while driving it does 360s."));
    m.Float(L("Drehtempo", "Spin rate"), g_spinDeg, -720.0f, 720.0f, 15.0f, "%.0f °/s",
            L("Grad pro Sekunde, das Vorzeichen ist die Richtung. 360 = eine Umdrehung pro Sekunde.", "Degrees per second, the sign is the direction. 360 = one turn per second."));

    VehicleLightsSection(m);
    m.Section(L("REIFEN", "TYRES"));
    {
        unsigned flat = game::FlatTyres(car);
        static const char* const kWheelDe[] = {"VL", "VR", "HL", "HR"};
        static const char* const kWheelEn[] = {"FL", "FR", "RL", "RR"};
        std::string st;
        for (int w = 0; w < 4; ++w)
            if (flat & (1u << w)) st += std::string(st.empty() ? "" : ", ") + (S.lang == 1 ? kWheelDe[w] : kWheelEn[w]);
        m.Info(L("Platt", "Flat"), st.empty() ? L("keiner", "none") : st.c_str(),
               L("Bit 0/1 und 2/3 sind je eine Achse. Dass 0/1 vorne ist, ist vermutet (übliche EA-Reihenfolge).",
                 "Bits 0/1 and 2/3 are one axle each. That 0/1 is the front is assumed (usual EA order)."));
        static const char* const kSelDe[] = {"alle vier", "vorne links", "vorne rechts", "hinten links", "hinten rechts", "beide vorne", "beide hinten", "zufälliger Reifen"};
        static const char* const kSelEn[] = {"all four", "front left", "front right", "rear left", "rear right", "both front", "both rear", "random tyre"};
        m.List(L("Reifen", "Tyre"), g_tyreSel, S.lang == 1 ? kSelDe : kSelEn, 8);
        if (m.Action(L("Platzen lassen", "Burst"),
                     L("Wie ein Nagelband: der spieleigene Reifenplatzer mit Knall. Ein platter Reifen hat nur noch halben Grip.",
                       "Like a spike strip: the game's own puncture with the bang. A flat tyre has half the grip."))) {
            static const unsigned kMask[] = {0xF, 1, 2, 4, 8, 3, 0xC, 0};
            unsigned mask = kMask[g_tyreSel];
            if (!mask) {
                unsigned free = ~flat & 0xF;
                int n = 0, pick;
                for (int w = 0; w < 4; ++w) n += (free >> w) & 1;
                pick = n ? (int)((GetTickCount() / 7) % n) : -1;
                for (int w = 0; w < 4 && pick >= 0; ++w)
                    if ((free >> w) & 1 && pick-- == 0) mask = 1u << w;
            }
            int n = mask ? game::PunctureTyres(car, mask) : 0;
            m.Notify(n ? F(L("%d Reifen geplatzt", "%d tyre(s) burst"), n).c_str() : L("Schon platt", "Already flat"));
        }
        if (m.Action(L("Reifen reparieren", "Fix tyres"), L("Nur die Reifen, der Schaden bleibt.", "Only the tyres, damage stays.")))
            m.Notify(game::RepairTyres(car) ? L("Reifen repariert", "Tyres fixed") : L("Ging nicht", "Did not work"));
    }
    m.Section(L("SCHADEN & KAROSSERIE", "DAMAGE & BODYWORK"));
    if (m.Action(L("Totalschaden", "Wreck it"), L("Alle Zonen auf 100 % und Qualm aus dem Motor - nur für die Optik.", "All zones to 100 % and smoke from the engine - just for the looks."))) {
        game::SetDamage(car, 100.0f);
        m.Notify(L("Totalschaden!", "Totalled!"));
    }
    bool hasHood = false, hasTrunk = false;
    bool dmgOn = game::HoodTrunk(car, hasHood, hasTrunk);
    const char* noDmg = L("Schaden aus", "damage off");
    const char* noPart = L("hat dieses Auto nicht", "not on this car");
    if (m.Action(L("Motorhaube aufspringen lassen", "Pop the hood"),
                 L("Schadenszone 0 auf 75 % - ab 70 % klappt das Spiel die Haube auf. Nur bei Autos mit 'bouncehood' in vehicle.ini. Von hinten sieht man sie oft nicht - Motorhauben-Kamera nehmen.",
                   "Damage zone 0 to 75 % - above 70 % the game flips the hood open. Only on cars with 'bouncehood' in vehicle.ini. Often hidden from the chase camera - use the hood view."),
                 !dmgOn ? noDmg : !hasHood ? noPart : nullptr))
        m.Notify(!dmgOn ? L("Schadensmodell nicht aktiv", "Damage model not active") : !hasHood ? L("Dieses Auto hat keine Klappe vorne", "This car has no opening hood")
                 : game::SetZoneDamage(car, 0, 75.0f) ? L("Haube auf", "Hood open") : L("Ging nicht", "Did not work"));
    if (m.Action(L("Kofferraum aufspringen lassen", "Pop the trunk"),
                 L("Schadenszone 7 auf 95 % - ab 90 % geht der Kofferraum auf. Nur bei Autos mit 'bouncetrunk' in vehicle.ini.",
                   "Damage zone 7 to 95 % - above 90 % the trunk opens. Only on cars with 'bouncetrunk' in vehicle.ini."),
                 !dmgOn ? noDmg : !hasTrunk ? noPart : nullptr))
        m.Notify(!dmgOn ? L("Schadensmodell nicht aktiv", "Damage model not active") : !hasTrunk ? L("Dieses Auto hat keinen Kofferraumdeckel", "This car has no opening trunk")
                 : game::SetZoneDamage(car, 7, 95.0f) ? L("Kofferraum auf", "Trunk open") : L("Ging nicht", "Did not work"));
    if (m.Action(L("Haube und Kofferraum reparieren", "Fix hood and trunk"), L("Setzt nur die Zonen 0 und 7 zurück.", "Resets only zones 0 and 7."))) {
        bool ok = game::SetZoneDamage(car, 0, 0.0f) && game::SetZoneDamage(car, 7, 0.0f);
        m.Notify(ok ? L("Repariert", "Fixed") : L("Schadensmodell nicht aktiv", "Damage model not active"));
    }
}

const char* GroupText(Group g, const char* cops, const char* racers, const char* traffic) {
    return g == G_COPS ? cops : g == G_RACERS ? racers : traffic;
}

void GroupActions(Menu& m, Group g) {
    const bool cops = g == G_COPS;
    if (m.Action(GroupText(g, L("Cops wegschleudern", "Launch cops"), L("Gegner wegschleudern", "Launch racers"), L("Verkehr wegschleudern", "Launch traffic")),
                 L("Schießt sie mit ~80 km/h nach oben und zufällig zur Seite.", "Shoots them upwards at ~50 mph with a random sideways kick."))) {
        int n = ForGroup(g, [](int, uintptr_t c) { Launch(c); });
        m.Notify(L("%d Autos fliegen", "%d cars airborne"), n);
    }
    if (m.Action(GroupText(g, L("Cops anhalten", "Stop cops"), L("Gegner anhalten", "Stop racers"), L("Verkehr anhalten", "Stop traffic")),
                 L("Nimmt ihnen sofort jede Bewegung (Car::ResetDynamics).", "Removes all their motion instantly (Car::ResetDynamics)."))) {
        int n = ForGroup(g, [](int, uintptr_t c) { Stop(c); });
        m.Notify(L("%d Autos gestoppt", "%d cars stopped"), n);
    }
    bool allFrozen = true, any = false;
    for (int i = 0; i < game::kMaxCars; ++i)
        if (InGroup(i, g)) {
            any = true;
            if (!(g_frozenMask & (1u << i))) allFrozen = false;
        }
    bool fr = any && allFrozen;
    if (m.Toggle(GroupText(g, L("Cops festhalten", "Hold cops in place"), L("Gegner festhalten", "Hold racers in place"), L("Verkehr festhalten", "Hold traffic in place")), fr,
                 L("Hält sie jeden Physik-Tick an ihrer aktuellen Stelle fest.", "Pins them to their current spot every physics tick."))) {
        for (int i = 0; i < game::kMaxCars; ++i)
            if (InGroup(i, g)) Freeze(i, fr);
    }
    if (g == G_TRAFFIC) {
        bool allRem = true;
        for (int i = 0; i < game::kMaxCars; ++i)
            if (InGroup(i, G_TRAFFIC) && !(g_removedMask & (1u << i))) allRem = false;
        if (m.Toggle(L("Verkehr ganz entfernen", "Remove all traffic"), allRem,
                     L("Nimmt alle Verkehrsautos über das Recycling des Spiels von der Strecke und lässt sie nicht wieder erscheinen.",
                       "Takes every traffic car off the track via the game's recycling and keeps it from coming back."))) {
            int n = 0;
            for (int i = 0; i < game::kMaxCars; ++i)
                if (InGroup(i, G_TRAFFIC) && RemoveCar(i, allRem)) ++n;
            m.Notify(allRem ? L("%d Verkehrsautos entfernt", "%d traffic cars removed") : L("%d Verkehrsautos dürfen wieder", "%d traffic cars allowed again"), n);
        }
    }
    if (g == G_RACERS && m.Action(L("Gegner hinter mich setzen", "Put racers behind me"),
                          L("Reiht alle Gegner 15 m hinter dir auf, mit deinem Tempo.", "Lines all racers up 15 m behind you, at your speed."))) {
        uintptr_t me = game::PlayerCar();
        int n = 0;
        for (int i = 0; i < game::kMaxCars; ++i)
            if (InGroup(i, G_RACERS) && PlaceRelative(game::CarAt(i), me, -15.0f - 9.0f * (n / 2), (n % 2) ? 2.5f : -2.5f)) ++n;
        m.Notify(L("%d Gegner hinter dir", "%d racers behind you"), n);
    }
    if (g != G_TRAFFIC && m.Action(cops ? L("Cops schrotten", "Wreck cops") : L("Gegner schrotten", "Wreck racers"),
                 cops ? L("Cops in einer Verfolgung bleiben mit qualmendem Motor liegen und sind raus. Alle anderen sehen nur kaputt aus (wenn Schaden aktiv ist).",
                          "Cops in a pursuit stop with a smoking engine and are out of it. All others only look wrecked (if damage is enabled).")
                      : L("Setzt ihr Schadensmodell auf 100 % (nur wenn Schaden aktiv ist).", "Sets their damage model to 100 % (only if damage is enabled)."))) {
        int n = 0;
        for (int i = 0; i < game::kMaxCars; ++i)
            if (InGroup(i, g) && (copwreck::Wreck(game::CarAt(i)) || game::SetDamage(game::CarAt(i), 100.0f))) ++n;
        m.Notify(n ? L("%d Autos geschrottet", "%d cars wrecked") : L("Schadensmodell nicht aktiv", "Damage model not active"), n);
    }
}

void OtherCarsPage(Menu& m) {
    m.Title(L("ANDERE AUTOS", "OTHER CARS"));
    uintptr_t me = game::PlayerCar();
    if (!me) {
        m.Info("Status", L("kein Rennen aktiv", "no race running"));
        return;
    }
    m.Section(L("Einzelnes Auto", "SINGLE CAR"));
    for (int i = 0; i < game::kMaxCars; ++i) {
        uintptr_t car = game::CarAt(i);
        if (!car || i == game::PlayerIndex()) continue;
        float d = Distance(car, me);
        std::string right = d >= 0 ? F("%.0f m", d) : "";
        if (g_frozenMask & (1u << i)) right = L("fest · ", "held · ") + right;
        if (IsParked(car)) right = L("geparkt · ", "parked · ") + right;
        if (copwreck::IsWreck(car)) right = L("Schrott · ", "wrecked · ") + right;
        if (m.Sub(CarLabel(i).c_str(), CarPage, nullptr, right.c_str())) g_selCar = i;
    }
    m.Section("COPS");
    GroupActions(m, G_COPS);
    m.Section(L("GEGNER", "RACERS"));
    GroupActions(m, G_RACERS);
    m.Section(L("VERKEHR", "TRAFFIC"));
    TrafficItems(m);
    if (AnyInGroup(G_TRAFFIC)) GroupActions(m, G_TRAFFIC);
    FormationSection(m);

    m.Section(L("KRAFTFELD", "FORCE FIELD"));
    m.Toggle(L("Kraftfeld", "Force field"), g_field,
             L("Stößt Autos in deiner Nähe ständig weg. Mit negativer Stärke wird es ein Magnet.",
               "Keeps pushing nearby cars away. With negative strength it becomes a magnet."));
    const char* targets[] = {"Cops", L("Gegner", "Racers"), L("Verkehr", "Traffic"), L("Alle", "Everyone")};
    m.List(L("Wirkt auf", "Affects"), g_fieldTarget, targets, 4);
    m.Float(L("Radius", "Radius"), g_fieldRadius, 5.0f, 100.0f, 5.0f, "%.0f m");
    m.Float(L("Stärke", "Strength"), g_fieldPower, -60.0f, 150.0f, 5.0f, "%.0f m/s²",
            L("Beschleunigung in der Mitte des Felds, nach außen hin abnehmend. Negativ = Magnet.",
              "Acceleration at the centre, fading towards the edge. Negative = magnet."));

    m.Section("CHAOS", L("Bausteine für den Chaos-Modus (Rennen → Chaos), hier auch einzeln. Sie schieben die Autos über ihre Physik - ein Replay danach weicht ab.",
                         "Building blocks of the chaos mode (Race → Chaos), usable on their own here. They push cars through their physics - a replay afterwards will deviate."));
    m.Toggle(L("Orbit: Autos kreisen um dich", "Orbit: cars circle around you"), g_orbit,
             L("Autos der Gruppe in deiner Nähe (Kreis + 60 m) werden eingefangen und fahren - eher rutschen - auf einem Kreis um dich herum, auch wenn du fährst.",
               "Cars of the group near you (circle + 60 m) are captured and go - slide, really - round you on a circle, also while you drive."));
    if (g_orbit) {
        m.List(L("  Wirkt auf", "  Affects"), g_orbitTarget, targets, 4);
        m.Float(L("  Radius", "  Radius"), g_orbitRadius, 6.0f, 60.0f, 1.0f, "%.0f m");
        m.Float(L("  Drehtempo", "  Spin rate"), g_orbitSpeed, -3.0f, 3.0f, 0.1f, "%.1f rad/s", L("Negativ = andersherum.", "Negative = the other way round."));
        m.Info(L("  Eingefangen", "  Captured"), F("%d", BitCount(g_orbitMask)).c_str());
    }
    m.Toggle(L("Bounce: Autos hüpfen", "Bounce: cars hop"), g_bounce,
             L("Jedes Auto der Gruppe springt wieder ab, sobald es einen Moment Bodenkontakt hat (Kontakt-Byte der Räder).",
               "Every car of the group hops again as soon as it touches the ground for a moment (the wheels' contact bytes)."));
    if (g_bounce) {
        m.List(L("  Wirkt auf", "  Affects"), g_bounceTarget, targets, 4);
        m.Toggle(L("  Du auch", "  You too"), g_bounceMe);
        m.Float(L("  Sprungkraft", "  Hop strength"), g_bounceVy, 3.0f, 25.0f, 1.0f, "%.0f m/s", L("9 m/s ≈ 4 m hoch.", "9 m/s ≈ 4 m high."));
    }
    m.Toggle(L("Zufällige Reifenplatzer", "Random flat tyres"), g_flats,
             L("Alle paar Sekunden platzt einem zufälligen Auto der Gruppe ein Reifen - mit der Platzer-Funktion und dem Knall des Spiels (wie beim Nagelband).",
               "Every few seconds a random car of the group gets a flat - with the game's own puncture and bang (like a spike strip)."));
    if (g_flats) {
        m.List(L("  Wirkt auf", "  Affects"), g_flatsTarget, targets, 4);
        m.Toggle(L("  Du auch", "  You too"), g_flatsMe);
        m.Float(L("  Alle", "  Every"), g_flatsEvery, 2.0f, 60.0f, 1.0f, "%.0f s");
        if (m.Action(L("  Alle Reifen reparieren", "  Repair all tyres"))) {
            int n = 0;
            for (int i = 0; i < game::kMaxCars; ++i)
                if (game::CarAt(i) && game::FlatTyres(game::CarAt(i)) && game::RepairTyres(game::CarAt(i))) ++n;
            m.Notify(L("%d Autos repariert", "%d cars repaired"), n);
        }
    }

}

// ------------------------------------------------------------------------------ AI per car (RE-7 ai_control_report B)
// Every AI car (and the player's AIPlayer) gets its 8-byte driving command from the entity's vtable slot +0xA0, called
// at 0x4A5075 in AICar::UpdateControls 0x4A5000 (B.1). We put our own call there: a parked car skips its driver and
// gets the game's stop controls 0x4CD060 instead, so it keeps physics and collisions (B.2).
constexpr uintptr_t kCtlCall = 0x4A5075, kStopControls = 0x4CD060;
constexpr uintptr_t kVtAIRacer = 0x662DB8, kVtPerp = 0x663080;
constexpr int E_CAR = 0x170, E_KINEMATIC_SPEED = 0x190, CAR_AI_SPEED = 0x240;
typedef void(__fastcall* CtlFn)(uintptr_t e, int edx, void* cmd);  // __thiscall(command*), ret 4
struct Parked { uintptr_t car, ent; };
constexpr int kMaxParked = 32;
Parked g_parked[kMaxParked];
volatile int g_parkedN = 0;
bool g_ctlHooked = false;
struct SpeedOv { uintptr_t car; float fac, orig, written; };
SpeedOv g_speedOv[kMaxParked];
int g_speedN = 0;

void __fastcall CtlHook(uintptr_t e, uintptr_t vt, void* cmd) {
    for (int k = 0, n = g_parkedN; k < n; ++k) {
        if (g_parked[k].ent != e) continue;
        memset(cmd, 0, 8);
        ((CtlFn)kStopControls)(e, 0, cmd);  // native parking: handbrake, zero speed request, settles the car
        uintptr_t car = g_parked[k].car;
        if (fabsf(game::SpeedMps(car)) < 0.5f) {
            uint8_t* c = (uint8_t*)cmd;
            c[5] = 0, c[6] = 0;     // no throttle, no brake (brake would reverse an automatic)
            *(uint32_t*)c |= 2;     // handbrake
        }
        *(float*)(e + E_KINEMATIC_SPEED) = 0.0f;  // no kinematic travel once it is out of the physics window
        return;
    }
    ((CtlFn)(*(uintptr_t*)(vt + 0xA0)))(e, 0, cmd);
}

bool InstallCtlHook() {
    if (g_ctlHooked) return true;
    static const uint8_t want[6] = {0xFF, 0x92, 0xA0, 0x00, 0x00, 0x00};
    if (memcmp((const void*)kCtlCall, want, 6) != 0) {
        util::Log("KI pro Auto: Aufruf bei 0x4A5075 unbekannt - Parken nicht verfügbar");
        return false;
    }
    uint8_t code[6] = {0xE8, 0, 0, 0, 0, 0x90};
    *(int32_t*)(code + 1) = (int32_t)((uintptr_t)&CtlHook - (kCtlCall + 5));
    if (!game::WriteCode(kCtlCall, code, 6)) return false;
    g_ctlHooked = true;
    util::Log("KI pro Auto: Steuer-Aufruf 0x4A5075 umgeleitet (Parken möglich)");
    return true;
}

uintptr_t EntityOf(uintptr_t car) {
    uintptr_t e = car ? util::ReadOr<uintptr_t>(car + game::CAR_RACER, 0) : 0;
    return e && util::ReadOr<uintptr_t>(e + E_CAR, 0) == car ? e : 0;
}

// ---- remove a car from the track (RE-1 recipes D2 / B6b). Traffic: the game's own recycling (body off +
// TrafficCar::Update 0x4CB620) and a filter on the traffic spawn call 0x4CC528 so it does not come back. Racers and
// cops: entity vf06(0) and both body flags off; the AI update tries to wake them again, so it is repeated each tick.
constexpr uintptr_t kTrafficSpawnCall = 0x4CC528, kTrafficSpawn = 0x4CBED0, kTrafficUpdate = 0x4CB620;
uint32_t g_removedMask = 0;
uintptr_t g_removedCar[game::kMaxCars];
game::Placement g_removedAt[game::kMaxCars];
uint8_t g_removedFlag2[game::kMaxCars];
bool g_trafficHooked = false;

char __fastcall TrafficSpawnHook(uintptr_t e, int, uintptr_t playerEntity) {
    for (int i = 0; i < game::kMaxCars; ++i)
        if ((g_removedMask & (1u << i)) && EntityOf(g_removedCar[i]) == e) return 0;  // stays removed
    typedef char(__fastcall * Fn)(uintptr_t, int, uintptr_t);
    return ((Fn)kTrafficSpawn)(e, 0, playerEntity);
}

bool InstallTrafficSpawnHook() {
    if (g_trafficHooked) return true;
    uint8_t cur[5];
    if (!util::Read(kTrafficSpawnCall, cur) || cur[0] != 0xE8 || *(int32_t*)(cur + 1) != (int32_t)(kTrafficSpawn - (kTrafficSpawnCall + 5))) {
        util::Log("Autos entfernen: Verkehrs-Aufruf 0x4CC528 unbekannt");
        return false;
    }
    int32_t rel = (int32_t)((uintptr_t)&TrafficSpawnHook - (kTrafficSpawnCall + 5));
    g_trafficHooked = game::WriteCode(kTrafficSpawnCall + 1, &rel, 4);
    util::Log("Autos entfernen: Verkehrs-Spawn 0x4CC528 %s", g_trafficHooked ? "gefiltert" : "NICHT gefiltert");
    return g_trafficHooked;
}

bool SafeSetActive(uintptr_t e, int on) {
    __try {
        uintptr_t vt = util::Ptr(e);
        typedef void(__fastcall * Fn)(uintptr_t, int, int);
        ((Fn)util::Ptr(vt + 0x18))(e, 0, on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool SafeTrafficUpdate(uintptr_t e) {
    __try {
        typedef void(__fastcall * Fn)(uintptr_t, int);
        ((Fn)kTrafficUpdate)(e, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool RemoveCar(int i, bool remove) {
    uintptr_t car = game::CarAt(i), e = EntityOf(car), b = game::Body(car);
    uint32_t bit = 1u << i;
    if (!car || !e || !b || i == game::PlayerIndex()) return false;
    if (remove) {
        if (g_removedMask & bit) return true;
        g_removedCar[i] = car;
        game::GetPlacement(car, g_removedAt[i]);
        g_removedFlag2[i] = util::ReadOr<uint8_t>(b + game::BODY_ACTIVE + 1, 1);
        g_frozenMask &= ~bit;
        bool ok;
        if (IsTraffic(i)) {
            InstallTrafficSpawnHook();
            util::Write<uint8_t>(b + game::BODY_ACTIVE, 0);
            ok = SafeTrafficUpdate(e);
        } else {
            ok = SafeSetActive(e, 0);
            util::Write<uint8_t>(b + game::BODY_ACTIVE + 1, 0);
        }
        if (ok) g_removedMask |= bit;
        util::Log("Auto %d entfernt: %s", i, ok ? "ok" : "Fehler");
        return ok;
    }
    if (!(g_removedMask & bit)) return true;
    g_removedMask &= ~bit;
    if (IsTraffic(i)) return true;  // the game spawns it again in its own time
    bool ok = SafeSetActive(e, 1);
    util::Write<uint8_t>(b + game::BODY_ACTIVE + 1, g_removedFlag2[i]);
    if (ok) game::WarpCar(car, g_removedAt[i], false, -1, 1.0f);
    return ok;
}

void RemovedTick() {
    for (int i = 0; i < game::kMaxCars; ++i) {
        if (!(g_removedMask & (1u << i))) continue;
        uintptr_t car = game::CarAt(i);
        if (car != g_removedCar[i]) {  // a new race
            g_removedMask &= ~(1u << i);
            continue;
        }
        uintptr_t b = game::Body(car), e = EntityOf(car);
        if (IsTraffic(i) || !b || !e) continue;
        if (util::ReadOr<uint8_t>(b + game::BODY_ACTIVE, 0) != 0) {  // the AI woke it again
            SafeSetActive(e, 0);
            util::Write<uint8_t>(b + game::BODY_ACTIVE + 1, 0);
        }
    }
}

bool IsParked(uintptr_t car) {
    for (int k = 0; k < g_parkedN; ++k)
        if (g_parked[k].car == car) return true;
    return false;
}

bool SetParked(uintptr_t car, bool on) {
    for (int k = 0; k < g_parkedN; ++k)
        if (g_parked[k].car == car) {
            if (on) return true;
            g_parked[k] = g_parked[g_parkedN - 1];
            g_parkedN = g_parkedN - 1;
            return true;
        }
    if (!on) return true;
    uintptr_t e = EntityOf(car);
    if (!e || g_parkedN >= kMaxParked || !InstallCtlHook()) return false;
    g_parked[g_parkedN] = {car, e};
    g_parkedN = g_parkedN + 1;
    replay::Note(replay::CH_STOP);
    return true;
}

// the skill block of an AIRacer / Perp (B.4): skill uint16 at +0, attitude int32 at +8
uintptr_t SkillBlock(uintptr_t car) {
    uintptr_t e = EntityOf(car);
    if (!e) return 0;
    uintptr_t vt = util::ReadOr<uintptr_t>(e, 0);
    uintptr_t b = vt == kVtAIRacer ? e + 0x2C4 : vt == kVtPerp ? e + 0x2E0 : 0;
    if (!b) return 0;
    uint16_t sk = util::ReadOr<uint16_t>(b, 0xFFFF);
    int at = util::ReadOr<int>(b + 8, -1);
    return sk <= 10 && at >= 0 && at <= 5 ? b : 0;  // only when the fields look like the report says
}

float SpeedFactor(uintptr_t car) {
    for (int k = 0; k < g_speedN; ++k)
        if (g_speedOv[k].car == car) return g_speedOv[k].fac;
    return 1.0f;
}

void SetSpeedFactor(uintptr_t car, float f) {
    for (int k = 0; k < g_speedN; ++k)
        if (g_speedOv[k].car == car) {
            g_speedOv[k].fac = f;
            g_speedOv[k].written = -1.0f;  // write again next tick
            return;
        }
    if (g_speedN >= kMaxParked) return;
    float orig = util::ReadOr<float>(car + CAR_AI_SPEED, 1.0f);
    g_speedOv[g_speedN++] = {car, f, orig, -1.0f};
    replay::Note(replay::CH_TUNING);
}

// every tick: drop entries of cars that are gone, hold the speed factors (C+0x240, B.3 option 1)
void AiTick() {
    for (int k = g_parkedN - 1; k >= 0; --k)
        if (!game::IsCar(g_parked[k].car) || EntityOf(g_parked[k].car) != g_parked[k].ent) {
            g_parked[k] = g_parked[g_parkedN - 1];
            g_parkedN = g_parkedN - 1;
        }
    for (int k = g_speedN - 1; k >= 0; --k) {
        SpeedOv& o = g_speedOv[k];
        if (!game::IsCar(o.car)) {
            o = g_speedOv[--g_speedN];
            continue;
        }
        float live = util::ReadOr<float>(o.car + CAR_AI_SPEED, o.orig);
        if (o.written >= 0.0f && live != o.written) o.orig = live;  // the game set a new value (restart)
        float want = o.orig * o.fac;
        if (o.fac == 1.0f) {
            if (live != o.orig) util::Write<float>(o.car + CAR_AI_SPEED, o.orig);
            o = g_speedOv[--g_speedN];
            continue;
        }
        if (live != want) util::Write<float>(o.car + CAR_AI_SPEED, want);
        o.written = want;
    }
}

void CarAiSection(Menu& m, uintptr_t car) {
    m.Section(L("KI", "AI"), L("Steuerung dieses Autos durch die KI des Spiels (Rezepte aus dem RE-7-Bericht). Gilt bis zum Rennende; ein Replay danach weicht ab.",
                               "How the game's AI drives this car (recipes from the RE-7 report). Lasts until the race ends; a replay afterwards will deviate."));
    bool parked = IsParked(car);
    if (m.Toggle(L("KI abschalten (parken)", "Switch AI off (park)"), parked,
                 L("Das Auto hält mit der Park-Funktion des Spiels an und bleibt mit Handbremse stehen - es bleibt aber ein echtes Auto: anschiebbar, rammbar, im Rennen gewertet. Ein Cop in einer laufenden Verfolgung bleibt Teil davon.",
                   "The car stops with the game's own parking function and stays put with the handbrake - but it remains a real car: pushable, rammable, still counted in the race. A cop in a running pursuit stays part of it.")))
        if (!SetParked(car, parked)) m.Notify(L("Geht bei diesem Auto nicht", "Not possible for this car"));
    float f = SpeedFactor(car);
    if (m.Float(L("Tempo-Faktor", "Speed factor"), f, 0.3f, 1.3f, 0.05f, "×%.2f",
                L("Multipliziert den KI-Tempofaktor des Autos. Langsamer wirkt zuverlässig; über ×1 bremst das Spiel teils selbst wieder ein.",
                  "Multiplies the car's AI speed factor. Slower works reliably; above ×1 the game partly caps it again.")))
        SetSpeedFactor(car, f);
    uintptr_t b = SkillBlock(car);
    if (b) {
        int sk = util::ReadOr<uint16_t>(b, 0);
        if (m.Int(L("Können", "Skill"), sk, 0, 10, 1, "%d",
                  L("AIRacers.ini skill (0-10): Tempo in der Kurve und Wahl der Abzweigungen.",
                    "AIRacers.ini skill (0-10): cornering speed and choice of branches.")))
            util::Write<uint16_t>(b, (uint16_t)sk);
        int at = util::ReadOr<int>(b + 8, 3);
        if (at < 1) at = 3;
        int sel = at - 1;
        static const char* const kAttDe[] = {"ängstlich", "vorsichtig", "neutral", "aggressiv", "wütend"};
        static const char* const kAttEn[] = {"timid", "cautious", "neutral", "aggressive", "angry"};
        if (m.List(L("Haltung", "Attitude"), sel, S.lang == 1 ? kAttDe : kAttEn, 5,
                   L("AIRacers.ini attitude: wie das Auto anderen ausweicht. Aggressiv und wütend rächen sich nach einem Rempler an dir und jagen dich eine Weile.",
                     "AIRacers.ini attitude: how the car avoids others. Aggressive and angry take revenge on you after a bump and hunt you for a while.")))
            util::Write<int>(b + 8, sel + 1);
    }
    m.EndSection();
}

void CarPage(Menu& m) {
    int i = g_selCar;
    uintptr_t car = game::CarAt(i), me = game::PlayerCar();
    m.Title(L("AUTO", "CAR"));
    if (!car || !me) {
        m.Info("Status", L("Auto nicht mehr da", "car is gone"));
        return;
    }
    float dmg = game::DamagePercent(car);
    m.Info(CarLabel(i).c_str(), F("#%d", i).c_str());
    m.Info(L("Tempo / Abstand", "Speed / distance"), F("%.0f %s  ·  %.0f m", ToUnit(game::SpeedMps(car)), Unit(), Distance(car, me)).c_str());
    m.Info(L("Schaden", "Damage"), dmg >= 0 ? F("%.0f %%", dmg).c_str() : "-");
    if (!game::CarActive(car))
        m.Info("Status", L("nicht auf der Strecke", "not on the track"),
               L("Geparkt: Verkehr außer Sichtweite oder ein Cop, der noch nicht im Einsatz ist.", "Parked: traffic out of range or a cop not deployed yet."));

    bool watching = g_spectate == i;
    if (m.Toggle(L("Zuschauen", "Spectate"), watching,
                 L("Kamera, HUD und Ton folgen diesem Auto (bei Verkehr nur die Kamera). Die Strecke wird um das Auto herum geladen - dein Auto steht so lange ohne Straße und blinkt. Beim Zurückschalten wird deine Strecke sofort wieder geladen.",
                   "Camera, HUD and sound follow this car (traffic: camera only). The track is loaded around that car - meanwhile your own car has no road and blinks. Switching back reloads your part of the track at once."))) {
        if (!watching) StopSpectating();
        else if (!Spectate(i)) m.Notify(L("Auto ist gerade nicht auf der Strecke", "This car is not on the track right now"));
    }
    bool fr = (g_frozenMask & (1u << i)) != 0;
    if (m.Toggle(L("Festhalten", "Hold in place"), fr, L("Hält das Auto an seiner aktuellen Stelle fest.", "Pins the car to its current spot."))) Freeze(i, fr);
    bool rem = (g_removedMask & (1u << i)) != 0;
    if (m.Toggle(L("Von der Strecke nehmen", "Remove from the track"), rem,
                 L("Verkehr: über das Recycling des Spiels, er kommt nicht wieder, bis du es ausschaltest. Gegner und Cops (experimentell): KI und Physik aus, das Auto bleibt geparkt; ausschalten setzt es an seine alte Stelle zurück. Ein Cop in einer laufenden Verfolgung kann die Verfolgung durcheinanderbringen.",
                   "Traffic: via the game's recycling, it does not come back until you switch this off. Racers and cops (experimental): AI and physics off, the car stays parked; switching off puts it back at its old spot. A cop in a running pursuit can confuse the pursuit.")))
        if (!RemoveCar(i, rem)) m.Notify(L("Ging nicht", "Failed"));
    if (m.Action(L("Wegschleudern", "Launch"))) Launch(car);
    if (m.Action(L("Anhalten", "Stop"))) Stop(car);
    if (m.Action(L("Nach vorne schießen", "Shoot forward"), L("+25 m/s über Car::SetSpeed.", "+25 m/s via Car::SetSpeed.")))
        game::CarSetSpeed(car, game::SpeedMps(car) + 25.0f);
    if (m.Action(L("Vor mich setzen", "Put in front of me"), L("20 m vor dir, mit deinem Tempo.", "20 m ahead of you, at your speed.")))
        m.Notify(PlaceRelative(car, me, 20.0f, 0.0f) ? L("Vor dir", "In front of you") : L("Ging nicht", "Failed"));
    if (m.Action(L("Hinter mich setzen", "Put behind me"), L("15 m hinter dir, mit deinem Tempo.", "15 m behind you, at your speed.")))
        m.Notify(PlaceRelative(car, me, -15.0f, 0.0f) ? L("Hinter dir", "Behind you") : L("Ging nicht", "Failed"));
    if (m.Action(L("Mich zu ihm teleportieren", "Teleport me to it"), L("Setzt dich 12 m hinter dieses Auto.", "Puts you 12 m behind this car.")))
        m.Notify(PlaceRelative(me, car, -12.0f, 0.0f) ? L("Teleportiert", "Teleported") : WarpText(g_lastWarp));
    if (m.Action(L("Auf die Straße setzen", "Put back on road"), L("Die Reset-Funktion des Spiels für dieses Auto.", "The game's own reset for this car.")))
        m.Notify(game::CarReset(car, 15.65f) ? L("Zurückgesetzt", "Reset done") : L("Reset gerade nicht möglich", "Reset not possible right now"));
    if (m.Action(L("Reparieren", "Repair"))) m.Notify(game::SetDamage(car, 0.0f) ? L("Repariert", "Repaired") : L("Schadensmodell nicht aktiv", "Damage model not active"));
    if (m.Action(L("Schrotten", "Wreck"))) m.Notify(copwreck::Wreck(car) || game::SetDamage(car, 100.0f) ? L("Geschrottet", "Wrecked") : L("Schadensmodell nicht aktiv", "Damage model not active"));
    CarAiSection(m, car);
}

// ------------------------------------------------------------------------------ teleport & camera
void TeleportPage(Menu& m) {
    m.Title("TELEPORT");
    uintptr_t me = game::PlayerCar();
    if (!me) {
        m.Info("Status", L("kein Rennen aktiv", "no race running"));
        return;
    }
    m.Section(L("WEGPUNKTE", "WAYPOINTS"));
    m.Int(L("Wegpunkt", "Waypoint"), g_wpSel, 1, kWaypoints, 1, "%d",
          L("Fünf Speicherplätze für dieses Rennen. Ein Teleport lädt die Strecke am Ziel vorher nach.",
            "Five slots for this race. A teleport loads the track at the target first."));
    Waypoint& w = g_wp[g_wpSel - 1];
    if (m.Action(L("Hier speichern", "Save here"), L("Merkt sich Position und Ausrichtung deines Autos.", "Remembers position and orientation of your car."))) {
        w.have = game::GetPlacement(me, w.p);
        w.node = game::TrackNode();
        m.Notify(w.have ? L("Wegpunkt %d gespeichert", "Waypoint %d saved") : L("Kein Auto", "No car"), g_wpSel);
    }
    std::string wpRight = w.have ? F(L("Abschnitt %d", "section %d"), w.node) : L("leer", "empty");
    if (m.Action(L("Hinteleportieren", "Teleport there"), nullptr, wpRight.c_str())) {
        if (!w.have) m.Notify(L("Wegpunkt %d ist leer", "Waypoint %d is empty"), g_wpSel);
        else m.Notify(WarpText(game::WarpCar(me, w.p, true, w.node, 1.0f)));
    }

    m.Section("CHECKPOINT");
    {
        static struct {
            bool have = false;
            game::Placement p;
            float v[3], w[3];
            int node = -1;
            uintptr_t car = 0;
        } cp;
        if (cp.car != me) cp.have = false, cp.car = me;  // belongs to this race
        if (m.Action(L("Checkpoint setzen", "Set checkpoint"),
                     L("Merkt sich Position, Richtung und Tempo deines Autos - für Sprünge und Stunts, die man öfter probieren will.",
                       "Remembers position, heading and speed of your car - for jumps and stunts you want to try again and again."))) {
            uintptr_t b = game::Body(me);
            cp.have = b && game::GetPlacement(me, cp.p) && util::Read(b + game::BODY_VEL, cp.v) && util::Read(b + game::BODY_ANGVEL, cp.w);
            cp.node = game::TrackNode();
            m.Notify(cp.have ? L("Checkpoint gesetzt", "Checkpoint set") : L("Kein Auto", "No car"));
        }
        if (m.Action(L("Zurück zum Checkpoint", "Back to the checkpoint"),
                     L("Setzt dich mit dem gemerkten Tempo zurück. Macht das Replay ab hier ungültig.", "Puts you back with the remembered speed. Makes the replay invalid from here."),
                     cp.have ? F("%.0f km/h", std::sqrt(cp.v[0] * cp.v[0] + cp.v[1] * cp.v[1] + cp.v[2] * cp.v[2]) * 3.6f).c_str() : L("leer", "empty"))) {
            if (!cp.have) {
                m.Notify(L("Erst einen Checkpoint setzen", "Set a checkpoint first"));
            } else {
                game::WarpResult r = game::WarpCar(me, cp.p, true, cp.node, 0.3f);
                uintptr_t b = game::Body(me);
                if (r == game::WARP_OK && b) util::Write(b + game::BODY_VEL, cp.v), util::Write(b + game::BODY_ANGVEL, cp.w);
                m.Notify(WarpText(r));
            }
        }
    }

    m.Section(L("ZIELE", "DESTINATIONS"));
    if (m.Action(L("Zur Startlinie", "To the start line"), L("Dein Startplatz aus der Startaufstellung (CarManager+700).", "Your grid spot (CarManager+700)."))) {
        game::Placement p;
        if (!game::StartPlacement(game::PlayerIndex(), p)) m.Notify(L("Startplatz unbekannt", "Grid spot unknown"));
        else m.Notify(WarpText(game::WarpCar(me, p, true, -1, 1.0f)));
    }
    if (m.Action(L("Zum Führenden", "To the leader"),
                 L("15 m hinter den Gegner mit den meisten Runden und dem kürzesten Restweg - auch wenn er weit weg ist. Der Platz kommt aus dem KI-Pfad, wie bei der Cop-Verstärkung, die Strecke dort wird nachgeladen.",
                   "15 m behind the racer with the most laps and the shortest distance left - even far away. The spot comes from the AI path, like the cops' backup, and the track there is loaded."))) {
        int best = -1, bestLap = -1, bestPlace = 99;
        float bestRem = 0.0f;
        // 1st choice: the game's own live ranking (AISystem racer list, place at entity+0x240)
        for (int i = 0; i < game::kMaxCars; ++i) {
            if (i == game::PlayerIndex() || game::CarIsCop(i)) continue;
            int pl = game::RacePlace(i);
            if (pl >= 0 && pl < bestPlace) best = i, bestPlace = pl;
        }
        for (int i = 0; best < 0 && i < game::kMaxCars; ++i) {
            uintptr_t c = game::CarAt(i);
            int lap;
            float rem;
            // far-away racers drive without physics (body+0x2D8 = 0) but are still in the race
            if (!c || i == game::PlayerIndex() || game::CarIsCop(i) || !game::RaceProgress(c, lap, rem)) continue;
            if (rem < 0.0f) rem = 1e30f;  // not measured yet: last of its lap
            if (lap > bestLap || (lap == bestLap && rem < bestRem)) best = i, bestLap = lap, bestRem = rem;
        }
        if (best < 0) {
            m.Notify(L("Kein Gegner gefunden", "No racer found"));
            util::Log("Zum Fuehrenden: nichts gefunden, Rangliste %d Eintraege", game::RankedCount());
            for (int i = 0; i < game::kMaxCars; ++i) {  // why: which entities the cars have
                uintptr_t c = game::CarAt(i);
                if (!c || i == game::PlayerIndex()) continue;
                uintptr_t r = util::Ptr(c + game::CAR_RACER);
                util::Log("  Auto %d: Entity %08X vt %08X Cop %d Platz %d Runde %d Rest %.0f", i, (unsigned)r, (unsigned)(r ? util::Ptr(r) : 0),
                          (int)game::CarIsCop(i), game::RacePlace(i), r ? util::ReadOr<int>(r + 0x238, -1) : -1, r ? util::ReadOr<float>(r + 0x234, -1.0f) : -1.0f);
            }
        } else {
            uintptr_t lead = game::CarAt(best);
            game::Placement spot;
            bool ok;
            if (game::PathSpot(lead, true, 15.0f, spot)) {
                g_lastWarp = game::WarpCar(me, spot, true, -1, 1.0f);
                ok = g_lastWarp == game::WARP_OK;
                util::Log("Zum Fuehrenden: Auto %d (Platz %d), Pfadpunkt %.0f/%.0f -> %d", best, game::RacePlace(best) + 1, spot.pos[0], spot.pos[2], (int)g_lastWarp);
            } else {
                ok = PlaceRelative(me, lead, -12.0f, 0.0f);
                util::Log("Zum Fuehrenden: Auto %d, kein Pfadpunkt - direkt dahinter -> %d", best, ok);
            }
            m.Notify(ok ? F(L("Hinter %s", "Behind %s"), CarLabel(best).c_str()).c_str() : WarpText(g_lastWarp));
        }
    }
    if (m.Action(L("Zum nächsten Cop", "To the nearest cop"), L("15 m hinter den nächsten aktiven Cop.", "15 m behind the nearest active cop."))) {
        int best = -1;
        float bestD = 1e30f;
        for (int i = 0; i < game::kMaxCars; ++i) {
            uintptr_t c = game::CarAt(i);
            if (!c || i == game::PlayerIndex() || !game::CarIsCop(i) || !game::CarActive(c)) continue;
            float d = Distance(c, me);
            if (d >= 0 && d < bestD) best = i, bestD = d;
        }
        if (best < 0) m.Notify(L("Kein Cop im Einsatz", "No cop deployed"));
        else m.Notify(PlaceRelative(me, game::CarAt(best), -15.0f, 0.0f) ? L("Beim Cop", "At the cop") : WarpText(g_lastWarp));
    }

    m.Section(L("KOORDINATEN", "COORDINATES"));
    float pos[3] = {};
    game::CarPos(me, pos);
    m.Info(L("Du bist bei", "You are at"), F("X %.0f  Y %.0f  Z %.0f", pos[0], pos[1], pos[2]).c_str(), L("Y ist die Höhe.", "Y is the height."));
    m.Float(L("Ziel X", "Target X"), g_tpX, -100000.0f, 100000.0f, 25.0f, "%.0f");
    m.Float(L("Ziel Z", "Target Z"), g_tpZ, -100000.0f, 100000.0f, 25.0f, "%.0f");
    float fw[3];
    float yawNow = game::Forward(me, fw) ? atan2f(fw[0], fw[2]) * 57.2957795f : 0.0f;
    if (yawNow < 0) yawNow += 360.0f;
    m.Toggle(L("Richtung vorgeben", "Set heading"), g_tpUseYaw,
             L("Aus: das Auto behält seine Ausrichtung. An: es steht danach waagerecht in der eingestellten Richtung.",
               "Off: the car keeps its orientation. On: afterwards it stands level, facing the chosen heading."));
    if (g_tpUseYaw)
        m.Float(L("Richtung", "Heading"), g_tpYaw, 0.0f, 355.0f, 5.0f, "%.0f°",
                F(L("0° = Richtung +Z, 90° = +X. Du schaust gerade nach %.0f°.", "0° = towards +Z, 90° = +X. You are facing %.0f° right now."), yawNow).c_str());
    if (m.Action(L("Aktuelle Position übernehmen", "Use current position"), L("Mit Richtung.", "Heading included."))) g_tpX = pos[0], g_tpZ = pos[2], g_tpYaw = floorf(yawNow + 0.5f);
    if (m.Action(L("Zu X / Z teleportieren", "Teleport to X / Z"),
                 L("Die Höhe sucht das Menü selbst (Bodenabfrage von oben). Geht nur, wenn dort ein Streckenabschnitt liegt.",
                   "The menu finds the height itself (ground query from above). Only works where a track section is."))) {
        game::Placement p;
        if (game::GetPlacement(me, p)) {
            p.pos[0] = g_tpX, p.pos[2] = g_tpZ;
            if (g_tpUseYaw) game::YawToRot(g_tpYaw * 0.01745329f, p.rot);
            m.Notify(WarpText(game::WarpCar(me, p, true, -1, 1.0f, true)));
        }
    }

    m.Section(L("STRECKE", "TRACK"));
    m.Info(L("Streckenabschnitt", "Track section"), F("%d / %d", game::TrackNode(), game::TrackNodeCount()).c_str(),
           L("Geladen sind immer nur drei Abschnitte um die Kamera.", "Only three sections around the camera are loaded."));
    if (m.Action(L("Strecke hier neu laden", "Reload track here"),
                 L("Für den Notfall: Straße unter dir fehlt und dein Auto blinkt endlos. Lädt den Abschnitt, in dem du stehst (passiert sonst automatisch nach einer Drittelsekunde).",
                   "Emergency: the road under you is missing and your car keeps blinking. Loads the section you are in (otherwise this happens automatically after a third of a second)."))) {
        switch (game::ResyncStreaming(pos)) {
        case game::STREAM_OK: m.Notify(L("Dein Abschnitt ist schon geladen", "Your section is loaded already")); break;
        case game::STREAM_MOVED: m.Notify(L("Strecke neu geladen", "Track reloaded")); break;
        case game::STREAM_BUSY: m.Notify(L("Gerade nicht (lädt noch, Splitscreen oder Replay)", "Not now (still loading, split screen or replay)")); break;
        default: m.Notify(L("Du stehst auf keinem Streckenabschnitt", "You are not on any track section")); break;
        }
    }
}

// ------------------------------------------------------------------------------ freecam
bool g_freecam = false;
bool g_heliCam = false;                  // the freecam rides under the police helicopter
float g_fcPos[3] = {};
float g_fcYaw = 0.0f, g_fcPitch = 0.0f;  // radians; yaw 0 looks along +Z, game coords are y-up
float g_fcFov = 60.0f;
float g_fcSpeed = 20.0f;                 // m/s
float g_fcNear = 0.1f;                   // near plane while flying; the game's chase cams use a bigger one
float g_fcGameNear = 0.0f, g_fcGameFar = 0.0f;
bool g_fcFreeze = false;                 // photo mode: simulation stands still
bool g_fcMouseHeld = false;
float g_fcRoll = 0.0f;                   // degrees, around the view direction
WORD g_fcPadPrev = 0xFFFF;               // pad buttons of the last frame; all "held" at the start, so the press that opened it does not count
// photo mode: the freecam plus a clean picture (HUD off, cinema bars, time stopped) in one go; leaving it puts back what was there
bool g_photo = false;
int g_f7Mode = 0;                        // what the freecam key starts: 0 = photo mode, 1 = plain freecam
bool g_photoHud = true, g_photoBars = true, g_photoTime = true;
struct PhotoPrev { bool hud, bars, frozen; } g_photoPrev;
bool g_hideHud = false;                  // race HUD (and the menu's status lines) hidden
uintptr_t g_hudHiddenBy = 0;             // HUD widget we set the hidden flag on
bool g_letterbox = false;                // the game's own cinema bars (<LETTERBOX> widget)
uintptr_t g_lbShownBy = 0;               // letterbox widget we made visible

// saved freecam positions (HP2Menu.ini, [Freecam] Slot1..5); world coords are per track
struct CamSlot { bool used = false; int track = -1; float pos[3] = {}; float yaw = 0, pitch = 0, fov = 60, roll = 0; };
constexpr int kCamSlots = 5;
CamSlot g_camSlots[kCamSlots];
bool g_camSlotsLoaded = false;
int g_camSlotSel = 1;

void LoadCamSlots() {
    if (g_camSlotsLoaded) return;
    g_camSlotsLoaded = true;
    for (int i = 0; i < kCamSlots; ++i) {
        char key[16], buf[256];
        sprintf_s(key, "Slot%d", i + 1);
        if (!GetPrivateProfileStringA("Freecam", key, "", buf, sizeof(buf), g_ini)) continue;
        CamSlot c;
        if (sscanf_s(buf, "%d,%f,%f,%f,%f,%f,%f,%f", &c.track, &c.pos[0], &c.pos[1], &c.pos[2], &c.yaw, &c.pitch, &c.fov, &c.roll) == 8) {
            c.used = true;
            g_camSlots[i] = c;
        }
    }
}

void SaveCamSlot(int i) {
    const CamSlot& c = g_camSlots[i];
    char key[16], buf[256];
    sprintf_s(key, "Slot%d", i + 1);
    sprintf_s(buf, "%d,%.3f,%.3f,%.3f,%.5f,%.5f,%.2f,%.2f", c.track, c.pos[0], c.pos[1], c.pos[2], c.yaw, c.pitch, c.fov, c.roll);
    WritePrivateProfileStringA("Freecam", key, c.used ? buf : nullptr, g_ini);
}

// shows the letterbox while wanted; only hides it again if we were the ones who showed it
void ApplyLetterbox() {
    if (!g_letterbox && !g_lbShownBy) return;
    uintptr_t lb = game::UiWidget((const char*)game::kStrLetterbox);
    if (g_letterbox) {
        if (!lb) return;
        uint32_t f = util::ReadOr<uint32_t>(lb + game::GW_FLAGS, 0);
        if (f & game::GW_HIDDEN) {
            util::Write<uint32_t>(lb + game::GW_FLAGS, f & ~(uint32_t)game::GW_HIDDEN);
            if (g_lbShownBy != lb) util::Log("Kinobalken an (Widget %08X, Flags %08X)", (unsigned)lb, f);
            g_lbShownBy = lb;
        }
    } else if (g_lbShownBy) {
        if (lb == g_lbShownBy) {
            uint32_t f = util::ReadOr<uint32_t>(lb + game::GW_FLAGS, 0);
            util::Write<uint32_t>(lb + game::GW_FLAGS, f | game::GW_HIDDEN);
            util::Log("Kinobalken aus");
        }
        g_lbShownBy = 0;
    }
}

// keeps the HUD hidden while wanted (the game may rebuild it); only clears the flag we set ourselves
void ApplyHud() {
    if (!g_hideHud && !g_hudHiddenBy) return;
    uintptr_t hud = game::HudWidget();
    if (g_hideHud) {
        if (!hud) return;
        uint32_t f = util::ReadOr<uint32_t>(hud + game::GW_FLAGS, 0);
        if (!(f & game::GW_HIDDEN)) {
            util::Write<uint32_t>(hud + game::GW_FLAGS, f | game::GW_HIDDEN);
            if (g_hudHiddenBy != hud) util::Log("HUD ausgeblendet (Widget %08X)", (unsigned)hud);
            g_hudHiddenBy = hud;
        }
    } else if (g_hudHiddenBy) {
        if (hud == g_hudHiddenBy) {
            uint32_t f = util::ReadOr<uint32_t>(hud + game::GW_FLAGS, 0);
            util::Write<uint32_t>(hud + game::GW_FLAGS, f & ~(uint32_t)game::GW_HIDDEN);
            util::Log("HUD wieder sichtbar");
        }
        g_hudHiddenBy = 0;
    }
}
POINT g_fcAnchor = {};

// ---- Regie 2.0 state: car camera (freecam anchored to a car) and camera paths
uintptr_t g_ccCar = 0;                    // car the freecam is anchored to; g_fcPos/Yaw/Pitch/Roll are then car-local
int g_ccPreset = 0;                       // last car-camera preset
int g_ccMode = -1;                        // what is active: preset index, -2 = freecam attached by hand
int g_ccFrame = game::CAMFRAME_LEVEL;
float g_ccSmooth = 0.2f;                  // s, rotation lag of the car frame
float g_ccOrbit = 0.0f;                   // deg/s, the camera circles the car
bool g_ccGround = true;                   // anchored camera stays above the road
float g_ccFloor = -1e30f;
struct CamKey { float pos[3]; float yaw, pitch, fov, roll; };
struct CamPath {
    std::vector<CamKey> keys;
    bool carSpace = false;                // keys are car-local
    int frame = game::CAMFRAME_LEVEL;
    float smooth = 0.2f;
    int track = -1;
};
CamPath g_path;
float g_pathDur = 10.0f;
bool g_pathLoop = false, g_pathEase = true, g_pathHud = true;
bool g_pathPlay = false, g_pathHudSet = false;
float g_pathT = 0.0f;
int g_pathSel = 1, g_pathSlot = 1;


void FcForward(float out[3]) {
    float cp = cosf(g_fcPitch);
    out[0] = sinf(g_fcYaw) * cp;
    out[1] = sinf(g_fcPitch);
    out[2] = cosf(g_fcYaw) * cp;
}

bool FcFromGameCamera() {
    float eye[3], target[3], up[3], fov = 60.0f;
    if (!game::MainCamera(eye, target, &fov, up, &g_fcGameNear, &g_fcGameFar)) return false;
    float d[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]};
    float h = sqrtf(d[0] * d[0] + d[2] * d[2]);
    g_ccCar = 0;  // the game camera is in world space
    g_ccMode = -1;
    for (int i = 0; i < 3; ++i) g_fcPos[i] = eye[i];
    g_fcYaw = atan2f(d[0], d[2]);
    g_fcPitch = atan2f(d[1], h > 1e-4f ? h : 1e-4f);
    if (fov > 5.0f && fov < 150.0f) g_fcFov = fov;
    util::Log("Freecam ab Spielkamera: Auge %.1f %.1f %.1f, Ziel %.1f %.1f %.1f, oben %.2f %.2f %.2f, FOV %.1f, Near %.3f, Far %.0f%s", eye[0], eye[1],
              eye[2], target[0], target[1], target[2], up[0], up[1], up[2], fov, g_fcGameNear, g_fcGameFar,
              game::MirroredView() ? ", gespiegelt" : "");
    return true;
}

float MirrorSign() { return game::MirroredView() ? -1.0f : 1.0f; }

// camera basis from yaw/pitch/roll (roll in degrees, geometric = mirror sign already applied)
void AnglesToBasis(float yaw, float pitch, float rollDeg, float f[3], float up[3]) {
    float cp = cosf(pitch);
    f[0] = sinf(yaw) * cp, f[1] = sinf(pitch), f[2] = cosf(yaw) * cp;
    // true up = forward x right (right = strafe vector); roll tilts it towards right
    float r[3] = {cosf(yaw), 0.0f, -sinf(yaw)};
    float u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    float a = rollDeg * 0.01745329f;
    for (int i = 0; i < 3; ++i) up[i] = u[i] * cosf(a) + r[i] * sinf(a);
}

void BasisToAngles(const float f[3], const float up[3], float& yaw, float& pitch, float& rollDeg) {
    yaw = atan2f(f[0], f[2]);
    float h = sqrtf(f[0] * f[0] + f[2] * f[2]);
    pitch = atan2f(f[1], h > 1e-5f ? h : 1e-5f);
    float cp = cosf(pitch), ff[3] = {sinf(yaw) * cp, sinf(pitch), cosf(yaw) * cp};
    float r[3] = {cosf(yaw), 0.0f, -sinf(yaw)};
    float u[3] = {ff[1] * r[2] - ff[2] * r[1], ff[2] * r[0] - ff[0] * r[2], ff[0] * r[1] - ff[1] * r[0]};
    rollDeg = atan2f(up[0] * r[0] + up[1] * r[1] + up[2] * r[2], up[0] * u[0] + up[1] * u[1] + up[2] * u[2]) * 57.2957795f;
}

// re-expresses the freecam pose in another frame; car 0 = world. 'from' is the frame it is in now.
bool FcReframe(uintptr_t from, uintptr_t to, int toFrame) {
    float f[3], up[3], pos[3];
    AnglesToBasis(g_fcYaw, g_fcPitch, g_fcRoll * MirrorSign(), f, up);
    for (int i = 0; i < 3; ++i) pos[i] = g_fcPos[i];
    float P[3], R[3], U[3], F[3];
    if (from) {  // local -> world
        if (!game::CarFrame(from, g_ccFrame, P, R, U, F)) return false;
        float wp[3], wf[3], wu[3];
        for (int i = 0; i < 3; ++i) {
            wp[i] = P[i] + R[i] * pos[0] + U[i] * pos[1] + F[i] * pos[2];
            wf[i] = R[i] * f[0] + U[i] * f[1] + F[i] * f[2];
            wu[i] = R[i] * up[0] + U[i] * up[1] + F[i] * up[2];
        }
        for (int i = 0; i < 3; ++i) pos[i] = wp[i], f[i] = wf[i], up[i] = wu[i];
    }
    if (to) {  // world -> local
        if (!game::CarFrame(to, toFrame, P, R, U, F)) return false;
        float d[3] = {pos[0] - P[0], pos[1] - P[1], pos[2] - P[2]};
        auto dot = [](const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        float lp[3] = {dot(d, R), dot(d, U), dot(d, F)}, lf[3] = {dot(f, R), dot(f, U), dot(f, F)}, lu[3] = {dot(up, R), dot(up, U), dot(up, F)};
        for (int i = 0; i < 3; ++i) pos[i] = lp[i], f[i] = lf[i], up[i] = lu[i];
    }
    float roll;
    BasisToAngles(f, up, g_fcYaw, g_fcPitch, roll);
    g_fcRoll = roll * MirrorSign();
    for (int i = 0; i < 3; ++i) g_fcPos[i] = pos[i];
    return true;
}

// world position of the freecam (for saving slots, placing the car, the info line)
bool FcWorldPos(float out[3]) {
    for (int i = 0; i < 3; ++i) out[i] = g_fcPos[i];
    if (!g_ccCar) return true;
    float P[3], R[3], U[3], F[3];
    if (!game::CarFrame(g_ccCar, g_ccFrame, P, R, U, F)) return false;
    for (int i = 0; i < 3; ++i) out[i] = P[i] + R[i] * g_fcPos[0] + U[i] * g_fcPos[1] + F[i] * g_fcPos[2];
    return true;
}

// anchored camera: keep the eye 30 cm above the road under it. The ground is queried here (one frame before the
// hook uses it, the road height hardly changes in that time) from above both the camera and the car, so a camera
// that already sank below the road still finds the surface.
void UpdateCamFloor() {
    float floor = -1e30f;
    if (g_ccCar && g_ccGround) {
        float wp[3], P[3], R[3], U[3], F[3], gy;
        if (FcWorldPos(wp) && game::CarFrame(g_ccCar, g_ccFrame, P, R, U, F)) {
            float q[3] = {wp[0], (wp[1] > P[1] ? wp[1] : P[1]) + 2.5f, wp[2]};
            if (game::GroundHeight(q, gy) && gy < q[1] + 1.0f) floor = gy + 0.3f;
        }
    }
    // rise at once, sink smoothly (a kerb or a gap in the road mesh must not make the picture jump down)
    if (floor > g_ccFloor || floor < -1e29f) g_ccFloor = floor;
    else g_ccFloor += (floor - g_ccFloor) * 0.25f;
    game::SetFreeCamFloor(g_ccFloor);
}

bool PushFreecam() {
    float f[3], t[3], up[3];
    AnglesToBasis(g_fcYaw, g_fcPitch, g_fcRoll * MirrorSign(), f, up);
    for (int i = 0; i < 3; ++i) t[i] = g_fcPos[i] + f[i] * 10.0f;
    game::SetFreeCamAnchor(g_ccCar, g_ccFrame, g_ccSmooth);
    UpdateCamFloor();
    return game::SetFreeCam(true, g_fcPos, t, g_fcFov, g_fcNear, up);
}

bool StartFreecam();
void PathStop();

// "time stands still" for the free camera: the menu's own freeze in a race, the player's pause in a replay
bool TimeFrozen() { return replay::ControlsActive() ? replay::Get().paused : g_fcFreeze; }
void FreezeTime(bool on) {
    if (!replay::ControlsActive()) g_fcFreeze = on;
    else if (replay::Get().paused != on) replay::TogglePause();
}

void PhotoRestore() {
    if (!g_photo) return;
    g_photo = false;
    g_hideHud = g_photoPrev.hud;
    g_letterbox = g_photoPrev.bars;
    FreezeTime(g_photoPrev.frozen);
    util::Log("Fotomodus aus");
}

bool PhotoStart() {
    if (g_photo) return true;
    if (!StartFreecam()) return false;  // a freecam that is already flying stays where it is
    g_photoPrev = {g_hideHud, g_letterbox, TimeFrozen()};
    g_photo = true;
    if (g_photoHud) g_hideHud = true;
    if (g_photoBars) g_letterbox = true;
    if (g_photoTime) FreezeTime(true);
    util::Log("Fotomodus an (HUD %s, Balken %s, Zeit %s)", g_photoHud ? "aus" : "bleibt", g_photoBars ? "an" : "bleiben", g_photoTime ? "steht" : "läuft");
    return true;
}

int CamSlotLoad(int i) {  // 0 ok, 1 empty, 2 other track, 3 no race
    LoadCamSlots();
    const CamSlot& c = g_camSlots[i];
    if (!c.used) return 1;
    if (c.track != game::TrackIndex()) return 2;
    if (!StartFreecam()) return 3;
    PathStop();
    g_ccCar = 0, g_ccMode = -1;
    for (int k = 0; k < 3; ++k) g_fcPos[k] = c.pos[k];
    g_fcYaw = c.yaw, g_fcPitch = c.pitch, g_fcFov = c.fov, g_fcRoll = c.roll;
    PushFreecam();
    return 0;
}

bool CamSlotSave(int i) {
    if (!g_freecam) return false;
    LoadCamSlots();
    CamSlot& c = g_camSlots[i];
    // slots are world positions: an anchored camera is converted (it stays anchored)
    float sp[3] = {g_fcPos[0], g_fcPos[1], g_fcPos[2]}, sy = g_fcYaw, spi = g_fcPitch, sr = g_fcRoll;
    if (g_ccCar && !FcReframe(g_ccCar, 0, 0)) return false;
    c.used = true;
    c.track = game::TrackIndex();
    for (int k = 0; k < 3; ++k) c.pos[k] = g_fcPos[k];
    c.yaw = g_fcYaw, c.pitch = g_fcPitch, c.fov = g_fcFov, c.roll = g_fcRoll;
    for (int k = 0; k < 3; ++k) g_fcPos[k] = sp[k];
    g_fcYaw = sy, g_fcPitch = spi, g_fcRoll = sr;
    SaveCamSlot(i);
    util::Log("Kameraposition %d gespeichert: Strecke %d, %.1f %.1f %.1f", i + 1, c.track, c.pos[0], c.pos[1], c.pos[2]);
    return true;
}

const char* CamSlotText(int r) {
    switch (r) {
        case 0: return L("Kameraposition geladen", "Camera position loaded");
        case 1: return L("Speicherplatz ist leer", "Slot is empty");
        case 2: return L("Gespeichert auf einer anderen Strecke", "Saved on another track");
        default: return L("Geht nur im Rennen", "Only works in a race");
    }
}

void StopFreecam() {
    if (!g_freecam) return;
    PathStop();
    g_freecam = false;
    g_heliCam = false;
    g_fcMouseHeld = false;
    g_ccCar = 0, g_ccMode = -1;
    game::SetFreeCamAnchor(0);
    game::SetFreeCam(false);
    PhotoRestore();
    util::Log("Freecam aus");
}

bool StartFreecam() {
    if (g_freecam) return true;
    cinema::Stop();  // one owner of the free-camera hook
    if (!game::PlayerCar() || !FcFromGameCamera()) return false;
    if (!PushFreecam()) return false;
    input::TakeWheel();
    g_fcPadPrev = 0xFFFF;
    g_freecam = true;
    util::Log("Freecam an");
    return true;
}


// ---- car camera: presets are built from the car's own dimensions (car.ini WheelBase, track widths, height)
constexpr int kCcPresets = 8;
const char* CcName(int i) {
    static const char* de[kCcPresets] = {"Verfolger", "Verfolger tief (Tele)", "Radkamera", "Front (Hero)", "Seite", "Dach", "Heli", "Kreisen (Orbit)"};
    static const char* en[kCcPresets] = {"Chase", "Low chase (tele)", "Wheel cam", "Front (hero)", "Side", "Roof", "Heli", "Orbit"};
    if (i == -2) return L("Angeheftet (frei)", "Attached (free)");
    return i >= 0 && i < kCcPresets ? L(de[i], en[i]) : "?";
}

int WatchedIndex() { return g_spectate >= 0 ? g_spectate : game::PlayerIndex(); }
uintptr_t WatchedCar() { return g_spectate >= 0 ? game::CarAt(g_spectate) : game::PlayerCar(); }

bool ApplyCarPreset(int p, uintptr_t car) {
    game::CarSize z;
    game::GetCarSize(car, z);
    float hw = (z.frontTrack > z.rearTrack ? z.frontTrack : z.rearTrack) * 0.5f;  // half track
    float hl = z.wheelBase * 0.5f + 0.9f;                                          // half length incl. overhangs
    float ground = -z.cgHeight, roof = z.height - z.cgHeight;
    float eye[3] = {0, 0, 0}, look[3] = {0, 0, 0}, fov = 60.0f, smooth = 0.2f, orbit = 0.0f;
    int frame = game::CAMFRAME_LEVEL;
    auto set = [](float v[3], float x, float y, float zz) { v[0] = x, v[1] = y, v[2] = zz; };
    switch (p) {
        case 0: set(eye, 0, roof + 0.9f, -(hl + 4.2f)); set(look, 0, roof * 0.5f, hl); fov = 70; smooth = 0.3f; break;
        case 1: set(eye, 0, ground + 0.45f, -(hl + 9.0f)); set(look, 0, ground + 0.5f, 0); fov = 32; smooth = 0.2f; break;
        case 2: set(eye, -(hw + 0.35f), ground + 0.4f, -z.wheelBase * 0.15f); set(look, -(hw + 0.1f), ground + 0.35f, hl + 8.0f);
                fov = 80; frame = game::CAMFRAME_RIGID; smooth = 0.0f; break;
        case 3: set(eye, 0, ground + 0.6f, hl + 4.5f); set(look, 0, ground + 0.6f, 0); fov = 50; smooth = 0.15f; break;
        case 4: set(eye, hw + 5.5f, ground + 1.0f, 0); set(look, 0, ground + 0.6f, 0); fov = 45; smooth = 0.2f; break;
        case 5: set(eye, 0, roof + 0.3f, -0.3f); set(look, 0, roof - 0.1f, hl + 12.0f); fov = 75; frame = game::CAMFRAME_RIGID; smooth = 0.0f; break;
        case 6: set(eye, 0, 14.0f, -20.0f); set(look, 0, 0, 6.0f); fov = 50; smooth = 0.6f; break;
        default: set(eye, hw + 3.5f, ground + 1.5f, -(hl + 1.5f)); set(look, 0, ground + 0.6f, 0); fov = 55; smooth = 0.1f; orbit = 25; break;
    }
    float d[3] = {look[0] - eye[0], look[1] - eye[1], look[2] - eye[2]};
    float h = sqrtf(d[0] * d[0] + d[2] * d[2]);
    for (int i = 0; i < 3; ++i) g_fcPos[i] = eye[i];
    g_fcYaw = atan2f(d[0], d[2]);
    g_fcPitch = atan2f(d[1], h > 1e-4f ? h : 1e-4f);
    g_fcRoll = 0.0f;
    g_fcFov = fov;
    g_ccFrame = frame, g_ccSmooth = smooth, g_ccOrbit = orbit;
    g_ccCar = car, g_ccMode = g_ccPreset = p;
    util::Log("Auto-Kamera: %s an Auto %08X (Radstand %.2f, Spur %.2f, Höhe %.2f, Schwerpunkt %.2f)", CcName(p), (unsigned)car, z.wheelBase,
              hw * 2.0f, z.height, z.cgHeight);
    return PushFreecam();
}

int StartCarCam(int p) {  // 0 ok, 1 no race, 2 no car
    uintptr_t car = WatchedCar();
    if (!car) return 2;
    if (!StartFreecam()) return 1;
    PathStop();
    return ApplyCarPreset(p, car) ? 0 : 2;
}

int ToggleAttach() {  // 1 attached, 2 detached, 0 failed
    if (!StartFreecam()) return 0;
    PathStop();
    if (g_ccCar) {
        if (!FcReframe(g_ccCar, 0, 0)) return 0;
        g_ccCar = 0, g_ccMode = -1, g_ccOrbit = 0.0f;
        PushFreecam();
        return 2;
    }
    uintptr_t car = WatchedCar();
    if (!car || !FcReframe(0, car, g_ccFrame)) return 0;
    g_ccCar = car, g_ccMode = -2;
    PushFreecam();
    return 1;
}

// ---- camera paths: Catmull-Rom through the keyframes, time per segment by distance and turn
float WrapPi(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}
float Wrap180(float a) {
    while (a > 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
}
float CatRom(float p0, float p1, float p2, float p3, float u) {
    return 0.5f * (2 * p1 + (-p0 + p2) * u + (2 * p0 - 5 * p1 + 4 * p2 - p3) * u * u + (-p0 + 3 * p1 - 3 * p2 + p3) * u * u * u);
}

void PathEval(float s01, CamKey& out) {
    const std::vector<CamKey>& k = g_path.keys;
    int n = (int)k.size();
    if (n == 1) { out = k[0]; return; }
    bool loop = g_pathLoop && n >= 3;
    int segs = loop ? n : n - 1;
    auto K = [&](int i) -> const CamKey& {
        if (loop) return k[((i % n) + n) % n];
        return k[i < 0 ? 0 : i >= n ? n - 1 : i];
    };
    float w[64], total = 0.0f;
    for (int i = 0; i < segs; ++i) {
        const CamKey &a = K(i), &b = K(i + 1);
        float dx = b.pos[0] - a.pos[0], dy = b.pos[1] - a.pos[1], dz = b.pos[2] - a.pos[2];
        float turn = fabsf(WrapPi(b.yaw - a.yaw)) + fabsf(b.pitch - a.pitch) + fabsf(Wrap180(b.roll - a.roll)) * 0.01745f;
        w[i] = sqrtf(dx * dx + dy * dy + dz * dz) + turn * 4.0f + fabsf(b.fov - a.fov) * 0.05f + 0.25f;
        total += w[i];
    }
    float s = s01 < 0 ? 0 : s01 > 1 ? 1 : s01;
    if (g_pathEase && !loop) s = s * s * (3.0f - 2.0f * s);
    float x = s * total, acc = 0.0f;
    int seg = segs - 1;
    for (int i = 0; i < segs; ++i) {
        if (x <= acc + w[i]) { seg = i; break; }
        acc += w[i];
    }
    float u = (x - acc) / w[seg];
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    const CamKey &k0 = K(seg - 1), &k1 = K(seg), &k2 = K(seg + 1), &k3 = K(seg + 2);
    // even speed inside the segment: invert its arc length
    float pts[17][3], len[17];
    len[0] = 0.0f;
    for (int j = 0; j <= 16; ++j) {
        float t = j / 16.0f;
        for (int c = 0; c < 3; ++c) pts[j][c] = CatRom(k0.pos[c], k1.pos[c], k2.pos[c], k3.pos[c], t);
        if (j) {
            float dx = pts[j][0] - pts[j - 1][0], dy = pts[j][1] - pts[j - 1][1], dz = pts[j][2] - pts[j - 1][2];
            len[j] = len[j - 1] + sqrtf(dx * dx + dy * dy + dz * dz);
        }
    }
    if (len[16] > 0.05f) {
        float target = u * len[16];
        int j = 1;
        while (j < 16 && len[j] < target) ++j;
        float span = len[j] - len[j - 1];
        u = ((j - 1) + (span > 1e-5f ? (target - len[j - 1]) / span : 0.0f)) / 16.0f;
    }
    for (int c = 0; c < 3; ++c) out.pos[c] = CatRom(k0.pos[c], k1.pos[c], k2.pos[c], k3.pos[c], u);
    float y0 = k0.yaw, y1 = y0 + WrapPi(k1.yaw - y0), y2 = y1 + WrapPi(k2.yaw - y1), y3 = y2 + WrapPi(k3.yaw - y2);
    out.yaw = WrapPi(CatRom(y0, y1, y2, y3, u));
    out.pitch = CatRom(k0.pitch, k1.pitch, k2.pitch, k3.pitch, u);
    if (out.pitch > 1.55f) out.pitch = 1.55f;
    if (out.pitch < -1.55f) out.pitch = -1.55f;
    float r0 = k0.roll, r1 = r0 + Wrap180(k1.roll - r0), r2 = r1 + Wrap180(k2.roll - r1), r3 = r2 + Wrap180(k3.roll - r2);
    out.roll = Wrap180(CatRom(r0, r1, r2, r3, u));
    out.fov = CatRom(k0.fov, k1.fov, k2.fov, k3.fov, u);
    if (out.fov < 10.0f) out.fov = 10.0f;
    if (out.fov > 120.0f) out.fov = 120.0f;
}

void PathApply(const CamKey& k) {
    for (int i = 0; i < 3; ++i) g_fcPos[i] = k.pos[i];
    g_fcYaw = k.yaw, g_fcPitch = k.pitch, g_fcFov = k.fov, g_fcRoll = k.roll;
}

CamKey CurrentKey() {
    CamKey k;
    for (int i = 0; i < 3; ++i) k.pos[i] = g_fcPos[i];
    k.yaw = g_fcYaw, k.pitch = g_fcPitch, k.fov = g_fcFov, k.roll = g_fcRoll;
    return k;
}

void PathStop() {
    if (g_pathPlay) util::Log("Kamerafahrt gestoppt bei %.1f s", g_pathT);
    g_pathPlay = false;
    if (g_pathHudSet) {
        g_hideHud = false;
        g_pathHudSet = false;
    }
}

// puts the camera into the path's space (anchored to the watched car for car-relative paths)
bool PathEnterSpace() {
    if (!StartFreecam()) return false;
    if (g_path.carSpace) {
        uintptr_t car = WatchedCar();
        if (!car) return false;
        g_ccCar = car, g_ccMode = -2, g_ccFrame = g_path.frame, g_ccSmooth = g_path.smooth, g_ccOrbit = 0.0f;
    } else {
        g_ccCar = 0, g_ccMode = -1;
    }
    return true;
}

int PathAddKey(int replaceAt = -1) {  // 0 ok, 1 no freecam, 2 wrong space, 3 full
    if (!g_freecam) return 1;
    bool car = g_ccCar != 0;
    if (!g_path.keys.empty() && g_path.carSpace != car) return 2;
    if (g_path.keys.empty()) {
        g_path.carSpace = car, g_path.frame = g_ccFrame, g_path.smooth = g_ccSmooth, g_path.track = game::TrackIndex();
        g_ccOrbit = 0.0f;  // an orbiting camera would drift away from the keys
    }
    if (replaceAt >= 0 && replaceAt < (int)g_path.keys.size()) {
        g_path.keys[replaceAt] = CurrentKey();
        return 0;
    }
    if (g_path.keys.size() >= 32) return 3;
    g_path.keys.push_back(CurrentKey());
    g_pathSel = (int)g_path.keys.size();
    return 0;
}

const char* PathAddText(int r) {
    switch (r) {
        case 0: return nullptr;
        case 1: return L("Erst die Freecam einschalten", "Turn the freecam on first");
        case 2: return g_path.carSpace ? L("Diese Fahrt ist ans Auto geheftet - erst die Kamera anheften (G) oder die Fahrt löschen", "This path is car-relative - attach the camera (G) or clear the path")
                                       : L("Diese Fahrt liegt in der Welt - erst die Kamera lösen (G) oder die Fahrt löschen", "This path is in world space - detach the camera (G) or clear the path");
        default: return L("Maximal 32 Keyframes", "32 keyframes at most");
    }
}

int PathPlay() {  // 0 ok, 1 < 2 keys, 2 no race, 3 other track
    if (g_path.keys.size() < 2) return 1;
    if (!g_path.carSpace && g_path.track != game::TrackIndex()) return 3;
    if (!PathEnterSpace()) return 2;
    g_pathT = 0.0f;
    g_pathPlay = true;
    if (g_pathHud && !g_hideHud) g_hideHud = g_pathHudSet = true;
    CamKey k;
    PathEval(0.0f, k);
    PathApply(k);
    PushFreecam();
    util::Log("Kamerafahrt: %d Keyframes, %.1f s%s%s", (int)g_path.keys.size(), g_pathDur, g_path.carSpace ? ", am Auto" : "", g_pathLoop ? ", Schleife" : "");
    return 0;
}

const char* PathPlayText(int r) {
    switch (r) {
        case 1: return L("Mindestens 2 Keyframes nötig (K setzt einen)", "At least 2 keyframes needed (K adds one)");
        case 2: return L("Geht nur im Rennen", "Only works in a race");
        case 3: return L("Diese Fahrt gehört zu einer anderen Strecke", "This path belongs to another track");
        default: return L("Kamerafahrt läuft - P stoppt", "Camera path running - P stops");
    }
}

void PathTick(float dt) {
    g_pathT += dt;  // real time: also runs in the photo mode (frozen time = "bullet time" sweep)
    float s = g_pathDur > 0.1f ? g_pathT / g_pathDur : 1.0f;
    bool done = false;
    if (g_pathLoop) s -= floorf(s);
    else if (s >= 1.0f) s = 1.0f, done = true;
    if (g_path.carSpace) {
        uintptr_t car = WatchedCar();
        if (car) g_ccCar = car;
    }
    CamKey k;
    PathEval(s, k);
    PathApply(k);
    if (done) {
        PathStop();
        g_menu.Notify(L("Kamerafahrt fertig", "Camera path finished"));
    }
}

// a screenshot, and with it the test pictures of the light where there is light to test
void TakeShot() {
    shot::Request(S.shotMenu);
    if (lightcheck::withShot && world::lamps.on && world::TrackIsDark()) lightcheck::Start();
}

// keys only while flying with the menu closed (the game gets no keyboard then); pad: X HUD, Y bars, B time, A picture
void RegieKeys(WORD padHit) {
    using input::KeyHeld;
    static bool prev[8] = {};
    const int vk[8] = {'V', 'G', 'K', VK_DELETE, 'P', 'H', 'B', 'T'};
    const WORD pad[8] = {0, 0, 0, 0, 0, PAD_X, PAD_Y, PAD_B};
    if (padHit & PAD_A) TakeShot();
    for (int i = 0; i < 8; ++i) {
        bool down = KeyHeld(vk[i]);
        bool hit = (down && !prev[i]) || (padHit & pad[i]);
        prev[i] = down;
        if (!hit) continue;
        switch (i) {
            case 5: g_hideHud = !g_hideHud; break;
            case 6: g_letterbox = !g_letterbox; break;
            case 7: FreezeTime(!TimeFrozen()); break;
            case 0: {
                int p = g_ccMode >= 0 ? (g_ccPreset + (KeyHeld(VK_SHIFT) ? kCcPresets - 1 : 1)) % kCcPresets : g_ccPreset;
                int r = StartCarCam(p);
                if (r == 0) g_menu.Notify(L("Auto-Kamera: %s", "Car camera: %s"), CcName(p));
                else g_menu.Notify(L("Kein Auto zum Anheften", "No car to attach to"));
                break;
            }
            case 1: {
                int r = ToggleAttach();
                g_menu.Notify(r == 1 ? L("Freecam ans Auto geheftet", "Freecam attached to the car")
                              : r == 2 ? L("Freecam gelöst (frei in der Welt)", "Freecam detached (free in the world)")
                                       : L("Anheften geht gerade nicht", "Cannot attach right now"));
                break;
            }
            case 2: {
                int r = PathAddKey();
                if (r) g_menu.Notify("%s", PathAddText(r));
                else g_menu.Notify(L("Keyframe %d gesetzt%s", "Keyframe %d set%s"), (int)g_path.keys.size(),
                                   g_path.carSpace ? L(" (am Auto)", " (car-relative)") : "");
                break;
            }
            case 3:
                if (!g_path.keys.empty()) {
                    g_path.keys.pop_back();
                    g_menu.Notify(L("Letzten Keyframe gelöscht (%d übrig)", "Last keyframe removed (%d left)"), (int)g_path.keys.size());
                }
                break;
            default:
                if (g_pathPlay) {
                    PathStop();
                    g_menu.Notify(L("Kamerafahrt gestoppt", "Camera path stopped"));
                } else {
                    g_menu.Notify("%s", PathPlayText(PathPlay()));
                }
                break;
        }
    }
}

// path slots in HP2Menu.ini [CamPath1..3]
std::string PathSlotInfo(int slot) {
    char sec[16];
    sprintf_s(sec, "CamPath%d", slot);
    int n = GetPrivateProfileIntA(sec, "Count", 0, g_ini);
    if (n <= 0) return L("leer", "empty");
    int car = GetPrivateProfileIntA(sec, "CarSpace", 0, g_ini), track = GetPrivateProfileIntA(sec, "Track", -1, g_ini);
    char dur[32];
    GetPrivateProfileStringA(sec, "Duration", "10", dur, sizeof dur, g_ini);
    return car ? F(L("%d Keyframes · am Auto · %s s", "%d keyframes · car-relative · %s s"), n, dur)
               : F(L("%d Keyframes · Strecke %d%s · %s s", "%d keyframes · track %d%s · %s s"), n, track,
                   track == game::TrackIndex() ? L(" (diese)", " (this one)") : "", dur);
}

bool PathSave(int slot) {
    if (g_path.keys.empty()) return false;
    char sec[16], key[16], buf[256];
    sprintf_s(sec, "CamPath%d", slot);
    WritePrivateProfileStringA(sec, nullptr, nullptr, g_ini);  // drop old keys
    auto W = [&](const char* k, const char* v) { WritePrivateProfileStringA(sec, k, v, g_ini); };
    sprintf_s(buf, "%d", g_path.track), W("Track", buf);
    W("CarSpace", g_path.carSpace ? "1" : "0");
    sprintf_s(buf, "%d", g_path.frame), W("Frame", buf);
    sprintf_s(buf, "%.2f", g_path.smooth), W("Smooth", buf);
    sprintf_s(buf, "%.1f", g_pathDur), W("Duration", buf);
    W("Loop", g_pathLoop ? "1" : "0");
    W("Ease", g_pathEase ? "1" : "0");
    for (size_t i = 0; i < g_path.keys.size(); ++i) {
        const CamKey& k = g_path.keys[i];
        sprintf_s(key, "K%d", (int)i + 1);
        sprintf_s(buf, "%.3f,%.3f,%.3f,%.5f,%.5f,%.2f,%.2f", k.pos[0], k.pos[1], k.pos[2], k.yaw, k.pitch, k.fov, k.roll);
        W(key, buf);
    }
    sprintf_s(buf, "%d", (int)g_path.keys.size()), W("Count", buf);
    util::Log("Kamerafahrt in Platz %d gespeichert (%d Keyframes)", slot, (int)g_path.keys.size());
    return true;
}

bool PathLoad(int slot) {
    char sec[16], key[16], buf[256];
    sprintf_s(sec, "CamPath%d", slot);
    int n = GetPrivateProfileIntA(sec, "Count", 0, g_ini);
    if (n <= 0 || n > 32) return false;
    CamPath p;
    p.track = GetPrivateProfileIntA(sec, "Track", -1, g_ini);
    p.carSpace = GetPrivateProfileIntA(sec, "CarSpace", 0, g_ini) != 0;
    p.frame = GetPrivateProfileIntA(sec, "Frame", game::CAMFRAME_LEVEL, g_ini) ? game::CAMFRAME_LEVEL : game::CAMFRAME_RIGID;
    GetPrivateProfileStringA(sec, "Smooth", "0.2", buf, sizeof buf, g_ini);
    p.smooth = (float)atof(buf);
    for (int i = 0; i < n; ++i) {
        sprintf_s(key, "K%d", i + 1);
        GetPrivateProfileStringA(sec, key, "", buf, sizeof buf, g_ini);
        CamKey k;
        if (sscanf_s(buf, "%f,%f,%f,%f,%f,%f,%f", &k.pos[0], &k.pos[1], &k.pos[2], &k.yaw, &k.pitch, &k.fov, &k.roll) == 7) p.keys.push_back(k);
    }
    if (p.keys.empty()) return false;
    PathStop();
    GetPrivateProfileStringA(sec, "Duration", "10", buf, sizeof buf, g_ini);
    g_pathDur = (float)atof(buf);
    if (g_pathDur < 1.0f) g_pathDur = 1.0f;
    g_pathLoop = GetPrivateProfileIntA(sec, "Loop", 0, g_ini) != 0;
    g_pathEase = GetPrivateProfileIntA(sec, "Ease", 1, g_ini) != 0;
    g_path = p;
    g_pathSel = 1;
    return true;
}

// moves the free camera; keyboard/mouse/pad only while the menu is closed
// ---- camera from the police helicopter: the freecam sits under the real helicopter and keeps the watched car framed
float g_heliAim[3];
bool g_heliAimSet = false;

bool HeliCamTick(float dt) {
    float hp[3], cp[3];
    uintptr_t car = WatchedCar();
    if (!game::HeliPos(hp) || !car || !game::CarPos(car, cp)) return false;
    PathStop();
    g_ccCar = 0, g_ccMode = -1, g_ccOrbit = 0.0f;
    for (int i = 0; i < 3; ++i) g_fcPos[i] = hp[i];
    g_fcPos[1] -= 2.0f;  // the camera hangs under the cabin
    float k = g_heliAimSet ? 1.0f - std::exp(-4.0f * dt) : 1.0f;  // a hand-held aim that lags a little
    for (int i = 0; i < 3; ++i) g_heliAim[i] += (cp[i] + (i == 1 ? 0.5f : 0.0f) - g_heliAim[i]) * k;
    g_heliAimSet = true;
    float d[3] = {g_heliAim[0] - g_fcPos[0], g_heliAim[1] - g_fcPos[1], g_heliAim[2] - g_fcPos[2]};
    float h = sqrtf(d[0] * d[0] + d[2] * d[2]), dist = sqrtf(h * h + d[1] * d[1]);
    g_fcYaw = atan2f(d[0], d[2]);
    g_fcPitch = atan2f(d[1], h > 1e-4f ? h : 1e-4f);
    g_fcRoll = 0.0f;
    g_fcFov = (std::min)(60.0f, (std::max)(8.0f, 2.0f * atanf(9.0f / (std::max)(dist, 1.0f)) * 57.29578f));  // ~18 m wide at the car
    return PushFreecam();
}

void UpdateFreecam(float dt, bool menuOpen) {
    if (g_heliCam) {
        if (HeliCamTick(dt)) return;
        g_heliCam = false, g_heliAimSet = false;
        g_menu.Notify(L("Kein Hubschrauber mehr in der Luft", "No helicopter in the air any more"));
    }
    if (g_ccCar) {
        uintptr_t w = WatchedCar();
        if (w && w != g_ccCar && game::CarActive(w)) {
            g_ccCar = w;  // spectating another car: the camera moves over with the same framing
        } else if (!game::CarActive(g_ccCar)) {
            PathStop();
            g_ccOrbit = 0.0f;
            FcFromGameCamera();  // also drops the anchor
            g_menu.Notify(L("Auto ist weg - Freecam wieder frei", "Car is gone - freecam is free again"));
        }
    }
    {
        PadState pad = input::Pad();
        WORD now = pad.ok ? pad.buttons : 0, hit = (pad.buttons & PAD_RB) ? 0 : now & ~g_fcPadPrev;
        g_fcPadPrev = now;
        if (!menuOpen) RegieKeys(hit);
    }
    if (g_pathPlay) {
        g_fcMouseHeld = false;
        input::TakeWheel();
        PathTick(dt);
        if (!PushFreecam()) StopFreecam();
        return;
    }
    if (g_ccCar && g_ccOrbit != 0.0f) {  // circle around the car's vertical axis (real time, also when frozen)
        float th = g_ccOrbit * 0.01745329f * dt, c = cosf(th), sn = sinf(th);
        float x = g_fcPos[0], z = g_fcPos[2];
        g_fcPos[0] = x * c + z * sn;
        g_fcPos[2] = -x * sn + z * c;
        g_fcYaw = WrapPi(g_fcYaw + th);
    }
    if (!menuOpen) {
        using input::KeyHeld;
        PadState pad = input::Pad();
        float mv[3] = {0, 0, 0};  // right, up, forward
        float look[2] = {0, 0};   // yaw, pitch (rad/s)
        float zoom = 0;
        if (KeyHeld('W')) mv[2] += 1;
        if (KeyHeld('S')) mv[2] -= 1;
        if (KeyHeld('D')) mv[0] += 1;
        if (KeyHeld('A')) mv[0] -= 1;
        if (KeyHeld(VK_SPACE) || KeyHeld('R')) mv[1] += 1;
        if (KeyHeld('C') || KeyHeld('F')) mv[1] -= 1;
        if (KeyHeld(VK_RIGHT)) look[0] += 1.6f;
        if (KeyHeld(VK_LEFT)) look[0] -= 1.6f;
        if (KeyHeld(VK_UP)) look[1] += 1.2f;
        if (KeyHeld(VK_DOWN)) look[1] -= 1.2f;
        if (KeyHeld(VK_PRIOR)) zoom -= 1;  // Page Up: zoom in
        if (KeyHeld(VK_NEXT)) zoom += 1;   // Page Down: zoom out
        float roll = 0;
        if (KeyHeld('Q')) roll -= 1;
        if (KeyHeld('E')) roll += 1;
        g_fcFov -= input::TakeWheel() * 4.0f;  // wheel away from you = zoom in
        // number keys 1-5: jump to a saved position, Ctrl + number: save the current one
        static bool slotPrev[kCamSlots] = {};
        for (int i = 0; i < kCamSlots; ++i) {
            bool down = KeyHeld('1' + i);
            if (down && !slotPrev[i]) {
                if (KeyHeld(VK_CONTROL)) {
                    if (CamSlotSave(i)) g_menu.Notify(L("Kameraposition %d gespeichert", "Camera position %d saved"), i + 1);
                } else {
                    int r = CamSlotLoad(i);
                    g_menu.Notify("%s (%d)", CamSlotText(r), i + 1);
                }
            }
            slotPrev[i] = down;
        }
        if (KeyHeld(VK_ADD) || KeyHeld(VK_OEM_PLUS)) g_fcSpeed *= powf(2.0f, dt);
        if (KeyHeld(VK_SUBTRACT) || KeyHeld(VK_OEM_MINUS)) g_fcSpeed /= powf(2.0f, dt);
        float mul = 1.0f;
        if (KeyHeld(VK_SHIFT)) mul *= 4.0f;
        if (KeyHeld(VK_CONTROL)) mul *= 0.25f;
        if (pad.ok) {
            mv[0] += pad.lx;
            mv[2] += pad.ly;
            mv[1] += pad.rt - pad.lt;
            look[0] += pad.rx * 2.2f;
            look[1] += pad.ry * 1.6f;
            if (!(pad.buttons & PAD_RB)) {  // RB + D-pad down is the screenshot combo
                if (pad.buttons & PAD_UP) zoom -= 1;
                if (pad.buttons & PAD_DOWN) zoom += 1;
                if (pad.buttons & PAD_LEFT) roll -= 1;
                if (pad.buttons & PAD_RIGHT) roll += 1;
            }
            if (pad.buttons & PAD_RB) mul *= 4.0f;
            if (pad.buttons & PAD_LB) mul *= 0.25f;
        }
        // mouse look while the right button is held; the cursor is parked where the button went down
        if (KeyHeld(VK_RBUTTON)) {
            POINT p;
            GetCursorPos(&p);
            if (!g_fcMouseHeld) {
                g_fcMouseHeld = true;
                g_fcAnchor = p;
            } else {
                g_fcYaw += (game::MirroredView() ? -1.0f : 1.0f) * (p.x - g_fcAnchor.x) * 0.0035f;
                g_fcPitch -= (p.y - g_fcAnchor.y) * 0.0035f;
                SetCursorPos(g_fcAnchor.x, g_fcAnchor.y);
            }
        } else {
            g_fcMouseHeld = false;
        }
        if (game::MirroredView()) { mv[0] = -mv[0]; look[0] = -look[0]; }
        float zoomScale = g_fcFov / 60.0f;  // look slower when zoomed in
        g_fcYaw += look[0] * dt * zoomScale;
        g_fcPitch += look[1] * dt * zoomScale;
        const float lim = 1.55f;
        if (g_fcPitch > lim) g_fcPitch = lim;
        if (g_fcPitch < -lim) g_fcPitch = -lim;
        if (g_fcYaw > 3.14159265f) g_fcYaw -= 6.2831853f;
        if (g_fcYaw < -3.14159265f) g_fcYaw += 6.2831853f;
        g_fcFov += zoom * 40.0f * dt;
        g_fcRoll += roll * 45.0f * dt;
        if (g_fcRoll > 180.0f) g_fcRoll -= 360.0f;
        if (g_fcRoll < -180.0f) g_fcRoll += 360.0f;
        if (g_fcFov < 10.0f) g_fcFov = 10.0f;
        if (g_fcFov > 120.0f) g_fcFov = 120.0f;
        if (g_fcSpeed < 1.0f) g_fcSpeed = 1.0f;
        if (g_fcSpeed > 500.0f) g_fcSpeed = 500.0f;
        float f[3], r[3] = {cosf(g_fcYaw), 0.0f, -sinf(g_fcYaw)};
        FcForward(f);
        float step = g_fcSpeed * mul * dt * (g_ccCar ? 0.2f : 1.0f);  // around a car you want fine steps
        for (int i = 0; i < 3; ++i) g_fcPos[i] += (f[i] * mv[2] + r[i] * mv[0]) * step;
        g_fcPos[1] += mv[1] * step;
    } else {
        g_fcMouseHeld = false;
        input::TakeWheel();  // the wheel only zooms while you fly
    }
    if (!PushFreecam()) StopFreecam();
}

void TogglePhoto(Menu& m) {
    if (g_photo) {
        StopFreecam();
        m.Notify(L("Fotomodus aus", "Photo mode off"));
    } else if (PhotoStart()) {
        m.Close();  // the camera only flies while the menu is closed
        m.NotifyLong(7.0, F(L("Fotomodus - WASD fliegen, rechte Maustaste umsehen, Mausrad zoomen.\nH HUD · B Balken · T Zeit · %s Bild · %s Ende",
                              "Photo mode - WASD fly, right mouse button look, wheel zoom.\nH HUD · B bars · T time · %s picture · %s end"),
                            KeyName(S.shotVk).c_str(), KeyName(S.freecamVk).c_str()).c_str());
    } else {
        m.Notify(L("Der Fotomodus geht nur im Rennen", "Photo mode only works in a race"));
    }
}

void ToggleFreecam(Menu& m) {
    if (g_freecam) {
        StopFreecam();
        m.Notify(L("Freecam aus", "Freecam off"));
    } else if (StartFreecam()) {
        m.Notify(L("Freecam an - WASD, Leertaste/C, Q/E rollen, Mausrad zoomen, rechte Maustaste umsehen", "Freecam on - WASD, Space/C, Q/E roll, wheel zoom, right mouse look"));
    } else {
        m.Notify(L("Freecam geht nur im Rennen", "Freecam only works in a race"));
    }
}

void CarCamPage(Menu& m) {
    m.Title(L("AUTO-KAMERA", "CAR CAMERA"));
    if (!game::PlayerCar()) {
        m.Info("Status", L("kein Rennen aktiv", "no race running"));
        return;
    }
    m.Info(L("Folgt", "Follows"), CarLabel(WatchedIndex()).c_str(),
           L("Die Auto-Kamera hängt an dem Auto, dem die Kamera gerade folgt - ein anderes Auto über Kamera > Zuschauen wählen (dort wird auch die Strecke geladen).",
             "The car camera sticks to the car the camera follows right now - pick another one under Camera > Spectate (that also loads the track there)."));
    m.Info("Status", !g_freecam ? L("aus", "off") : g_ccCar ? CcName(g_ccMode) : L("Freecam (frei)", "freecam (free)"));
    const char* names[kCcPresets];
    for (int i = 0; i < kCcPresets; ++i) names[i] = CcName(i);
    if (m.List(L("Einstellung", "Preset"), g_ccPreset, names, kCcPresets,
               L("Fertige Kamerapositionen, berechnet aus Radstand, Spurbreite und Höhe des Autos. Bei aktiver Auto-Kamera sofort, sonst mit dem Knopf darunter. Bei geschlossenem Menü: V / Shift+V schaltet durch.",
                 "Ready-made camera spots, computed from the car's wheelbase, track width and height. Applies at once while the car camera runs, otherwise with the button below. With the menu closed: V / Shift+V cycles.")) &&
        g_freecam && g_ccCar)
        StartCarCam(g_ccPreset);
    if (m.Action(L("Auto-Kamera starten", "Start car camera"), L("Schaltet die Freecam ein und setzt sie auf die gewählte Einstellung.", "Turns the freecam on with the selected preset."))) {
        int r = StartCarCam(g_ccPreset);
        m.Notify(r == 0 ? L("Auto-Kamera an - WASD, Leertaste/C und Maus verschieben sie relativ zum Auto", "Car camera on - WASD, Space/C and mouse move it relative to the car")
                        : L("Geht gerade nicht", "Not possible right now"));
    }
    if (m.Action(g_ccCar ? L("Kamera vom Auto lösen (G)", "Detach camera from the car (G)") : L("Aktuelle Freecam ans Auto heften (G)", "Attach current freecam to the car (G)"),
                 L("Heften: Die Freecam bleibt genau so, wie sie gerade zum Auto steht, und fährt ab jetzt mit - jeder Blickwinkel wird zur Auto-Kamera. Lösen: Sie bleibt an der Stelle in der Welt stehen.",
                   "Attach: the freecam keeps exactly its current spot relative to the car and rides along from now on - any angle becomes a car camera. Detach: it stays at that spot in the world."))) {
        int r = ToggleAttach();
        m.Notify(r == 1 ? L("Angeheftet", "Attached") : r == 2 ? L("Gelöst", "Detached") : L("Geht gerade nicht", "Not possible right now"));
    }
    if (g_freecam && g_ccCar && m.Action(L("Zurück zur normalen Freecam", "Back to the normal freecam"), L("Löst die Kamera und setzt sie dorthin, wo die Spielkamera ist.", "Detaches the camera and moves it to where the game camera is."))) {
        PathStop();
        FcFromGameCamera();
        g_fcRoll = 0.0f, g_ccOrbit = 0.0f;
    }
    m.Section(L("VERHALTEN", "BEHAVIOUR"));
    static const char* frameDe[2] = {"Starr (wackelt mit)", "Horizont halten"};
    static const char* frameEn[2] = {"Rigid (moves with the body)", "Keep horizon level"};
    const char* frames[2] = {L(frameDe[0], frameEn[0]), L(frameDe[1], frameEn[1])};
    int fr = g_ccFrame;
    if (m.List(L("Ausrichtung", "Alignment"), fr, frames, 2,
               L("Starr: Die Kamera ist fest mit der Karosserie verbunden und neigt sich bei Kurven, Bremsen und Sprüngen mit (wie eine angeschraubte Kamera). Horizont halten: Sie folgt nur der Fahrtrichtung, der Horizont bleibt gerade.",
                 "Rigid: the camera is bolted to the body and tilts with corners, braking and jumps. Keep horizon level: it only follows the heading, the horizon stays straight."))) {
        if (g_ccCar) {
            uintptr_t car = g_ccCar;
            FcReframe(car, 0, 0);  // keep the picture: through world space into the new frame
            g_ccFrame = fr;
            FcReframe(0, car, fr);
        } else {
            g_ccFrame = fr;
        }
    }
    m.Float(L("Glättung", "Smoothing"), g_ccSmooth, 0.0f, 2.0f, 0.05f, "%.2f s",
            L("Wie träge die Kamera Drehungen des Autos folgt. 0 = sofort (starr), 0,2-0,5 = wie ein Kamerawagen, mehr = schwingt in Kurven weit aus.",
              "How lazily the camera follows the car's turns. 0 = instantly, 0.2-0.5 = like a camera car, more = swings wide in corners."));
    m.Toggle(L("Nicht unter die Straße", "Stay above the road"), g_ccGround,
             L("Hebt die Kamera an, wenn sie unter die Fahrbahn rutschen würde (Kuppen, Senken, Tele- und Front-Kamera). Fragt dazu jedes Bild den Boden unter der Kamera ab; abschalten für Aufnahmen durch den Boden.",
               "Lifts the camera when it would sink below the road (crests, dips, tele and front camera). Queries the ground under the camera every frame; turn off for shots through the floor."));
    m.Float(L("Kreisen", "Orbit"), g_ccOrbit, -90.0f, 90.0f, 5.0f, "%.0f °/s",
            L("Die Kamera kreist um das Auto (auch bei angehaltener Zeit - für 360-Grad-Fotos). 0 = aus, negativ = andersherum.",
              "The camera circles the car (also with time frozen - for 360 degree shots). 0 = off, negative = the other way."));
    m.Info(L("Steuerung", "Controls"), L("wie Freecam, relativ zum Auto", "like the freecam, relative to the car"),
           L("Bei geschlossenem Menü: WASD, Leertaste/C, Maus, Q/E und Mausrad verschieben, drehen und zoomen die Kamera im Bezug zum Auto (Tempo x0,2). V nächste Einstellung, G heften/lösen.",
             "With the menu closed: WASD, Space/C, mouse, Q/E and wheel move, turn and zoom the camera relative to the car (speed x0.2). V next preset, G attach/detach."));
}

void PathPage(Menu& m) {
    m.Title(L("KAMERAFAHRT", "CAMERA PATH"));
    if (!game::PlayerCar()) {
        m.Info("Status", L("kein Rennen aktiv", "no race running"));
        return;
    }
    int n = (int)g_path.keys.size();
    std::string st = !n ? std::string(L("leer - Taste K setzt einen", "empty - press K to add one"))
                        : F(L("%d Keyframes · %s", "%d keyframes · %s"), n,
                            g_path.carSpace ? L("am Auto", "car-relative") : F(L("Welt, Strecke %d", "world, track %d"), g_path.track).c_str());
    m.Info("Status", st.c_str(),
           L("Die Kamera fliegt weich durch alle Keyframes (Position, Blick, Zoom, Roll). Keyframes in der freien Freecam liegen in der Welt; mit angehefteter Kamera (G) fährt die ganze Fahrt mit dem Auto mit.",
             "The camera glides through all keyframes (position, view, zoom, roll). Keyframes set with the free freecam are in the world; with an attached camera (G) the whole path rides along with the car."));
    if (g_pathPlay)
        m.Info(L("Läuft", "Running"), F("%.1f / %.1f s", g_pathLoop ? fmodf(g_pathT, g_pathDur) : g_pathT, g_pathDur).c_str());
    if (m.Action(g_pathPlay ? L("Stoppen (P)", "Stop (P)") : L("Abspielen (P)", "Play (P)"),
                 L("Mit geschlossenem Menü sieht man die Fahrt ohne Menü. Läuft in Echtzeit, also auch bei angehaltener Zeit (Fotomodus) - so gehen Matrix-Kamerafahrten um ein stehendes Auto.",
                   "Close the menu to watch it without the menu. Runs in real time, so also with time frozen (photo mode) - for Matrix-style sweeps around a frozen car."))) {
        if (g_pathPlay) PathStop();
        else m.Notify("%s", PathPlayText(PathPlay()));
    }
    m.Float(L("Dauer", "Duration"), g_pathDur, 1.0f, 300.0f, 1.0f, "%.0f s", L("Zeit für die ganze Fahrt. Kurze Strecken zwischen Keyframes werden langsamer, lange schneller durchflogen - das Tempo bleibt gleichmäßig.",
                                                                              "Time for the whole path. The speed stays even: short gaps between keyframes take less time than long ones."));
    m.Toggle(L("Weich anfahren und abbremsen", "Ease in and out"), g_pathEase, L("Langsamer Start und sanftes Ende.", "Slow start and a gentle end."));
    m.Toggle(L("Schleife", "Loop"), g_pathLoop, L("Fliegt vom letzten Keyframe zurück zum ersten und immer weiter (ab 3 Keyframes).", "Flies from the last keyframe back to the first and on forever (3+ keyframes)."));
    m.Toggle(L("HUD während der Fahrt aus", "Hide HUD while playing"), g_pathHud, L("Blendet das Spiel-HUD für die Dauer der Fahrt aus.", "Hides the game HUD while the path plays."));

    m.Section("KEYFRAMES");
    if (m.Action(L("Keyframe anfügen (K)", "Add keyframe (K)"), L("Nimmt die aktuelle Freecam als nächsten Punkt. Entf löscht den letzten.", "Takes the current freecam as the next point. Delete removes the last one."))) {
        int r = PathAddKey();
        if (r) m.Notify("%s", PathAddText(r));
        else m.Notify(L("Keyframe %d gesetzt", "Keyframe %d set"), (int)g_path.keys.size());
    }
    if (n) {
        if (g_pathSel > n) g_pathSel = n;
        if (g_pathSel < 1) g_pathSel = 1;
        m.Int(L("Keyframe", "Keyframe"), g_pathSel, 1, n, 1, "%d");
        const CamKey& k = g_path.keys[g_pathSel - 1];
        m.Info(L("Werte", "Values"), F("X %.0f  Y %.0f  Z %.0f · FOV %.0f° · Roll %.0f°", k.pos[0], k.pos[1], k.pos[2], k.fov, k.roll).c_str());
        if (m.Action(L("Hinspringen", "Jump there"), L("Setzt die Freecam auf diesen Keyframe - zum Anschauen oder Nachbessern.", "Puts the freecam on this keyframe - to look or to fix it."))) {
            PathStop();
            if (PathEnterSpace()) {
                PathApply(g_path.keys[g_pathSel - 1]);
                PushFreecam();
            } else {
                m.Notify(L("Geht gerade nicht", "Not possible right now"));
            }
        }
        if (m.Action(L("Mit aktueller Kamera ersetzen", "Replace with current camera"))) {
            int r = PathAddKey(g_pathSel - 1);
            m.Notify("%s", r ? PathAddText(r) : L("Ersetzt", "Replaced"));
        }
        if (m.Action(L("Diesen Keyframe löschen", "Delete this keyframe"))) {
            PathStop();
            g_path.keys.erase(g_path.keys.begin() + (g_pathSel - 1));
            m.Notify(L("Gelöscht", "Deleted"));
        }
        if (m.Action(L("Alle löschen", "Delete all"))) {
            PathStop();
            g_path.keys.clear();
            m.Notify(L("Kamerafahrt geleert", "Camera path cleared"));
        }
    }

    m.Section(L("SPEICHERN", "SAVE"));
    m.Int(L("Speicherplatz", "Slot"), g_pathSlot, 1, 3, 1, "%d");
    m.Info(L("Inhalt", "Contents"), PathSlotInfo(g_pathSlot).c_str(),
           L("Fahrten in der Welt gehören zu ihrer Strecke, Fahrten am Auto gehen überall.", "World paths belong to their track, car-relative paths work anywhere."));
    if (m.Action(L("Laden", "Load"))) m.Notify(PathLoad(g_pathSlot) ? L("Kamerafahrt geladen", "Camera path loaded") : L("Speicherplatz ist leer", "Slot is empty"));
    if (m.Action(L("Aktuelle Fahrt speichern", "Save current path"), L("Schreibt Keyframes, Dauer und Optionen in HP2Menu.ini.", "Writes keyframes, duration and options to HP2Menu.ini.")))
        m.Notify(PathSave(g_pathSlot) ? L("Gespeichert", "Saved") : L("Keine Keyframes", "No keyframes"));
}

// ------------------------------------------------------------------------------ cinema camera & replay (RE-12)
std::string Clock(int records) {
    int sec = records / replay::RateHz();
    return F("%d:%02d", sec / 60, sec % 60);
}

// ---- hand-picked camera spots per track (INI [Spots<track>]: N, P1..Pn = x,y,z), fed to the director
float g_spotPts[cinema::kMaxSpots][3];
int g_spotCount = 0, g_spotTrack = -2;

void SpotsLoad(int track) {
    g_spotTrack = track, g_spotCount = 0;
    if (track >= 0) {
        char sec[24], key[16], buf[96];
        sprintf_s(sec, "Spots%d", track);
        int n = (int)GetPrivateProfileIntA(sec, "N", 0, g_ini);
        for (int k = 0; k < n && g_spotCount < cinema::kMaxSpots; ++k) {
            sprintf_s(key, "P%d", k + 1);
            float* p = g_spotPts[g_spotCount];
            if (GetPrivateProfileStringA(sec, key, "", buf, sizeof(buf), g_ini) && sscanf_s(buf, "%f,%f,%f", &p[0], &p[1], &p[2]) == 3) ++g_spotCount;
        }
    }
    cinema::SetSpots(g_spotPts, g_spotCount);
}

void SpotsSave() {
    if (g_spotTrack < 0) return;
    char sec[24], key[16], buf[96];
    sprintf_s(sec, "Spots%d", g_spotTrack);
    WritePrivateProfileStringA(sec, nullptr, nullptr, g_ini);  // drop the old list
    if (g_spotCount) {
        sprintf_s(buf, "%d", g_spotCount);
        WritePrivateProfileStringA(sec, "N", buf, g_ini);
        for (int k = 0; k < g_spotCount; ++k) {
            sprintf_s(key, "P%d", k + 1);
            sprintf_s(buf, "%.2f,%.2f,%.2f", g_spotPts[k][0], g_spotPts[k][1], g_spotPts[k][2]);
            WritePrivateProfileStringA(sec, key, buf, g_ini);
        }
    }
    cinema::SetSpots(g_spotPts, g_spotCount);
}

void SpotsFrame() {
    int t = game::PlayerCar() ? game::TrackIndex() : -1;
    if (t != g_spotTrack) SpotsLoad(t);
}

void SpotsSection(Menu& m) {
    m.Section(L("Kamerapunkte dieser Strecke", "CAMERA SPOTS OF THIS TRACK"),
              L("Eigene feste Kameraplätze wie die Streckenkameras im PS2-Replay: Die Regie nimmt für eine Straßenrand-Einstellung meist einen davon, wenn er 20-140 m vor dem Auto liegt und freie Sicht hat. Gespeichert pro Strecke in der INI.",
                "Your own fixed camera places like the trackside cameras of the PS2 replay: for a roadside shot the director usually takes one of them when it lies 20-140 m ahead of the car with a free view. Stored per track in the INI."));
    if (g_spotTrack < 0) {
        m.Info("Status", L("kein Rennen", "no race"));
        m.EndSection();
        return;
    }
    m.Info(L("Punkte", "Spots"), F(L("%d · benutzt: %d", "%d · used: %d"), g_spotCount, cinema::SpotsUsed()).c_str());
    if (m.Action(L("Hier einen Kamerapunkt setzen", "Set a camera spot here"),
                 L("Mit der Freecam (F7) an die Stelle fliegen, von der aus man das Auto vorbeifahren sehen soll, und hier drücken. Ohne Freecam: die Stelle 3 m über deinem Auto.",
                   "Fly the freecam (F7) to the place the car should be seen passing from and press here. Without the freecam: 3 m above your car."))) {
        float p[3];
        bool ok = true;
        if (g_freecam) p[0] = g_fcPos[0], p[1] = g_fcPos[1], p[2] = g_fcPos[2];
        else if (game::PlayerCar() && game::CarPos(game::PlayerCar(), p)) p[1] += 3.0f;
        else ok = false;
        if (!ok) m.Notify(L("Keine Position", "No position"));
        else if (g_spotCount >= cinema::kMaxSpots) m.Notify(L("Liste voll (64)", "List full (64)"));
        else {
            for (int i = 0; i < 3; ++i) g_spotPts[g_spotCount][i] = p[i];
            ++g_spotCount;
            SpotsSave();
            m.Notify(L("Kamerapunkt %d gesetzt", "Camera spot %d set"), g_spotCount);
        }
    }
    if (g_spotCount && m.Action(L("Letzten Punkt löschen", "Delete the last spot"))) {
        --g_spotCount;
        SpotsSave();
    }
    static double armT = -10;
    if (g_spotCount && m.Action(util::Seconds() - armT < 4 ? L("Sicher? Nochmal drücken", "Sure? Press again") : L("Alle Punkte dieser Strecke löschen", "Delete all spots of this track"))) {
        if (util::Seconds() - armT < 4) {
            armT = -10, g_spotCount = 0;
            SpotsSave();
        } else {
            armT = util::Seconds();
        }
    }
    m.EndSection();
}

void CinemaPage(Menu& m) {
    m.Title(L("KINO-KAMERA", "CINEMA CAMERA"));
    bool on = cinema::Active();
    if (m.Toggle(L("Kino-Kamera", "Cinema camera"), on,
                 L("Automatische Kamera wie bei einer TV-Übertragung oder im Rockstar Editor: Kameras am Straßenrand (Plätze aus der Sprungkamera-Logik des Spiels und dem KI-Fahrpfad), Kranfahrten, Parallelfahrt, Verfolger, tiefe Einschübe am Auto und Helikopter, geschnitten wie von einer Regie. Folgt dem Auto, dem du gerade zuschaust. Freecam (F7) schaltet sie ab.",
                   "Automatic camera like a TV broadcast or the Rockstar Editor: roadside cameras (spots from the game's jump-camera logic and the AI driving path), crane moves, tracking, chase, low inserts on the car and a helicopter, cut like a director would. Follows the car you are watching. The freecam (F7) turns it off."))) {
        if (on) {
            StopFreecam();
            uintptr_t car = game::PlayerCar() ? WatchedCar() : 0;
            if (!car || !cinema::Start(car)) m.Notify(L("Geht nur im Rennen", "Only works in a race"));
        } else {
            cinema::Stop();
        }
    }
    static const char* const kStyleDe[] = {"klassisch (v0.19)", "Regie"};
    static const char* const kStyleEn[] = {"classic (v0.19)", "director"};
    m.List(L("Stil", "Style"), cinema::cfg.style, S.lang == 1 ? kStyleDe : kStyleEn, 2,
           L("Klassisch: nur stehende Kameras am Straßenrand, starr aufs Auto. Regie: alle Einstellungsarten, Kamera-Operator, Handkamera, Zoom-Gesten und Schnitt-Regie. Gilt ab dem nächsten Schnitt.",
             "Classic: only stationary roadside cameras, locked onto the car. Director: all shot types, camera operator, handheld camera, zoom gestures and cutting. Takes effect at the next cut."));
    if (cinema::Active()) {
        m.Info(L("Einstellung", "Shot"), F("%d · %s", cinema::ShotCount(), cinema::ShotDetail(S.lang == 1)).c_str(),
               L("Nummer und Art der laufenden Einstellung. „Ohne Straßendaten“: Für dieses Auto gab es keinen KI-Fahrpfad (z. B. Verkehr), die Kamera steht dann neben seiner Fahrtrichtung.",
                 "Number and type of the current shot. \"No road data\": this car had no AI driving path (e.g. traffic); the camera then stands beside its heading."));
        m.Info(L("Live", "Live"), cinema::LiveInfo(S.lang == 1),
               L("Sicht = wie frei die Linie von der Kamera zum Auto ist (über der Straße frei, daneben zählen Leitplanken, Bäume und Hänge). Dazu der Abstand und die Detailstufe, mit der das Spiel das Auto gerade zeichnet (100 = volles Modell).",
                 "Sight = how free the line from the camera to the car is (over the road it is free, beside it barriers, trees and slopes count). Plus the distance and the detail the game draws the car with right now (100 = full model)."));
    }
    m.Section(L("REGIE", "DIRECTOR"));
    m.Float(L("Handkamera", "Handheld camera"), cinema::cfg.shake, 0.0f, 2.0f, 0.1f, "×%.1f",
            L("Langsames, deutliches Schwanken wie von Hand, ohne Zittern. Jede Einstellung würfelt aus, ob Stativ, leicht oder unruhig, und innerhalb einer Einstellung schwillt es an und ab. Mit Teleobjektiv sieht man es mehr. 0 = aus.",
              "Slow, visible sway like a hand-held camera, no jitter. Each shot rolls tripod, light or shaky, and within a shot it swells and fades. A long lens shows it more. 0 = off."));
    m.Float(L("Kamera-Operator", "Camera operator"), cinema::cfg.operatorLag, 0.0f, 2.0f, 0.1f, "×%.1f",
            L("Wie sehr der Schwenk dem Auto hinterherzieht: Fährt es dicht vorbei, kommt der Operator kurz nicht hinterher und fängt es wieder ein. Das Auto bleibt nah an der Bildmitte. 0 = starr aufs Auto.",
              "How much the pan trails the car: when it whips past close, the operator falls behind for a moment and catches it again. The car stays near the centre of the picture. 0 = locked onto the car."));
    m.Float(L("Zoom-Gesten", "Zoom gestures"), cinema::cfg.gestures, 0.0f, 2.0f, 0.1f, "×%.1f",
            L("Wie oft von Hand gezoomt wird: langsames Reinkriechen über die ganze Einstellung, ein kräftiger Dreh am Zoomring (1 bis 1,6 s, ab und zu ein schneller TV-Snap, sanft an und aus, ohne Nachfedern) oder Aufziehen. Läuft das Auto aus dem Bild, zieht der Operator langsam auf. 0 = nie.",
              "How often the zoom is worked by hand: slow creep in over the whole shot, a firm turn of the zoom ring (1 to 1.6 s, now and then a quick TV snap, eased in and out, no spring-back) or a pull out. When the car runs out of the picture the operator slowly zooms out. 0 = never."));
    m.Float(L("Schnitt-Tempo", "Cutting pace"), cinema::cfg.pace, 0.5f, 2.0f, 0.1f, "×%.1f",
            L("Unter 1 längere Einstellungen, über 1 schnellere Schnitte.", "Below 1 longer shots, above 1 quicker cuts."));
    float blendPct = cinema::cfg.blend * 100.0f;
    if (m.Float(L("Weiche Übergänge", "Soft transitions"), blendPct, 0.0f, 100.0f, 5.0f, "%.0f %%",
                L("Anteil der Schnitte, bei denen die Kamera stattdessen weich zur nächsten Position fährt. Standard 0 %: harte Schnitte wirken besser.", "Share of cuts where the camera moves smoothly to the next position instead. Default 0 %: hard cuts look better.")))
        cinema::cfg.blend = blendPct / 100.0f;
    m.Toggle(L("Auf der Straße bleiben", "Stay on the road"), cinema::cfg.keepOnRoad,
             L("Die Kamera sucht sich Plätze an der Straße, die dein Auto gleich entlangfährt. Hat die Strecke dort keine Straßenfläche, liegt der Platz zu hoch oder steht etwas im Weg, nimmt sie eine andere Einstellung. Aus = freiere Plätze, landet aber öfter in Felsen oder Häusern.",
                 "The camera looks for spots along the road your car is about to drive. If there is no road surface, the spot is too high or something is in the way, it picks another shot. Off = freer spots, but it ends up in rocks or houses more often."));
    m.Toggle(L("Protokoll (zum Abstimmen)", "Log (for tuning)"), cinema::cfg.log,
             (std::string(L("Schreibt pro Einstellung eine Zeile: Art, Länge, Schnittgrund, Abstand, wie mittig das Auto war, Anteil außerhalb des Bilds, Kamera neben der Straße, Sicht, steilster Blick, FOV und die Detailstufe des Autos. Datei: ",
                            "Writes one line per shot: type, length, reason for the cut, distance, how centred the car was, share out of the picture, camera beside the road, sight, steepest angle, FOV and the car's detail level. File: ")) +
              cinema::LogPath()).c_str());
    m.Toggle(L("Polizei und Gegner einbeziehen", "Include cops and rivals"), cinema::cfg.focusOthers,
             L("Ist ein Cop oder ein Gegner in der Nähe, nehmen manche Einstellungen ihn mit ins Bild, schwenken von ihm zum Auto oder zoomen aus dem Helikopter auf beide (TV-Zoom). Verkehr zählt nicht.",
               "With a cop or a rival nearby, some shots frame both cars, pan from it to your car or zoom in on both from the helicopter (TV zoom). Traffic does not count."));
    m.Section(L("EINSTELLUNGSARTEN", "SHOT TYPES"), L("Nur im Regie-Stil. Welche Arten die Regie verwenden darf.", "Director style only. Which shot types the director may use."));
    static const char* const kTypeDescDe[cinema::SHOT_COUNT] = {
        "Stehende Kamera am Straßenrand vor dem Auto (Sprungkamera-Platz), mal weit, mal mittel, mal nah.",
        "Die Kamera fährt während der Einstellung: hoch, runter, als Dolly am Rand entlang oder hoch über die Straße dem Auto entgegen.",
        "Ein Kamerawagen fährt neben dem Auto her, das Auto überholt ihn oder er holt auf.",
        "Hinter dem Auto: nah dran oder mit Teleobjektiv von weit hinten, gefedert wie ein Kamerawagen.",
        "Kurze Einschübe direkt am Auto: am Vorderrad, vor der Front oder am Heck, fest montiert, auf der Seite weg vom Straßenrand.",
        "Hoch und weit weg, kreist langsam um das Auto und zeigt die Umgebung. Ist Polizei oder ein Gegner in der Nähe, schwenkt er wie im TV hinüber und zoomt auf beide.",
        "Zwischenschnitt ohne Auto: Drohnenflug über die Straße voraus, Schwenk über die Landschaft oder Kran runter auf die Straße, wo das Auto gleich kommt. Danach harter Schnitt zurück zum Auto. Standardmäßig aus: ohne handverlesene Plätze pro Strecke landet sie oft an langweiligen Stellen."};
    static const char* const kTypeDescEn[cinema::SHOT_COUNT] = {
        "Stationary camera at the roadside ahead of the car (jump-camera spot), wide, medium or close.",
        "The camera moves during the shot: up, down, as a dolly along the edge or high over the road towards the car.",
        "A camera car drives beside the car; the car overtakes it or it catches up.",
        "Behind the car: close or with a long lens from far behind, sprung like a camera car.",
        "Short inserts right on the car: at the front wheel, in front of the nose or at the rear, rigidly mounted, on the side away from the road edge.",
        "High and far away, slowly circling the car and showing the surroundings. With a cop or rival nearby it swings over like TV and zooms in on both.",
        "Cutaway without the car: a drone flight over the road ahead, a pan over the landscape or a crane down onto the road where the car is about to come. Then a hard cut back to the car. Off by default: without hand-picked spots per track it often ends up at dull places."};
    for (int i = 0; i < cinema::SHOT_COUNT; ++i)
        m.Toggle(cinema::TypeName(i, S.lang == 1), cinema::cfg.types[i], S.lang == 1 ? kTypeDescDe[i] : kTypeDescEn[i]);
    m.Section(L("STRASSENRAND", "ROADSIDE"), L("Platzierung der stehenden Kameras, in beiden Stilen.", "Placement of the stationary cameras, in both styles."));
    m.Float(L("Höhe", "Height"), cinema::cfg.height, 0.5f, 40.0f, 0.5f, "%.1f m", L("Über dem Straßenrand. Die Sprungkamera des Spiels: 2 m.", "Above the road edge. The game's jump camera: 2 m."));
    m.Float(L("Abstand vom Rand", "Distance from the edge"), cinema::cfg.outward, 0.0f, 20.0f, 0.5f, "%.1f m",
            L("0 = genau am Straßenrand wie im Spiel. Weiter weg wirkt ruhiger, kann aber in Wänden, Felsen oder Bäumen landen.",
              "0 = right at the road edge like the game. Further away looks calmer but can end up inside walls, rocks or trees."));
    static const char* const kSideDe[] = {"wie im Spiel (Seite des Autos)", "abwechselnd", "zufällig"};
    static const char* const kSideEn[] = {"like the game (the car's side)", "alternating", "random"};
    m.List(L("Straßenseite", "Road side"), cinema::cfg.side, S.lang == 1 ? kSideDe : kSideEn, 3,
           L("Im Regie-Stil bleibt die Kamera eine Folge lang auf derselben Seite (180°-Regel) und wechselt erst nach einer neutralen Einstellung. „Wie im Spiel“ wählt dann nur die erste Seite.",
             "In director style the camera stays on one side for a sequence (180-degree rule) and only switches after a neutral shot. \"Like the game\" then only picks the first side."));
    m.Toggle(L("Abwechslung (tief / hoch)", "Variety (low / high)"), cinema::cfg.varied,
             L("Ab und zu eine Kamera dicht über dem Asphalt oder 7 m höher.", "Now and then a camera close to the tarmac or 7 m higher."));
    m.Float(L("Schnitt nach", "Cut after"), cinema::cfg.hold, 5.0f, 100.0f, 5.0f, "%.0f m",
            L("Neue Kamera, wenn das Auto so weit an der alten vorbei ist (spätestens nach 7 s).", "New camera once the car is this far past the old one (after 7 s at the latest)."));
    m.Section("ZOOM");
    static const char* const kZoomDe[] = {"fest", "wie die Sprungkamera", "TV-Zoom (Auto bleibt gleich groß)"};
    static const char* const kZoomEn[] = {"fixed", "like the jump camera", "TV zoom (the car keeps its size)"};
    m.List("Zoom", cinema::cfg.zoom, S.lang == 1 ? kZoomDe : kZoomEn, 3,
           L("Die Sprungkamera zoomt nur leicht: FOV × (1 − 0,5 / Abstand). Der TV-Zoom hält das Auto gleich groß im Bild.",
             "The jump camera zooms only slightly: FOV × (1 − 0.5 / distance). TV zoom keeps the car the same size in the picture."));
    m.Float(L("Blickwinkel (FOV)", "Field of view"), cinema::cfg.fov, 10.0f, 90.0f, 1.0f, "%.0f°",
            L("Sprungkamera: 35°. Beim TV-Zoom der weiteste Winkel.", "Jump camera: 35°. With TV zoom the widest angle."));
    m.Float(L("Bildbreite am Auto", "Picture width at the car"), cinema::cfg.frame, 3.0f, 40.0f, 0.5f, "%.1f m",
            L("Nur TV-Zoom: so breit ist der Ausschnitt dort, wo das Auto ist. Klein = nah dran.", "TV zoom only: how wide the picture is where the car is. Small = close up."));
    m.EndSection();
    SpotsSection(m);
    m.Info(L("Tipp", "Tip"), L("Autopilot + HUD aus + Kinobalken", "Autopilot + hide HUD + cinema bars"),
           L("Für Trailer: Autopilot fahren lassen (F6), unter Kamera → Regie HUD ausblenden und Kinobalken an. Geht auch im Replay.",
             "For trailers: let the autopilot drive (F6), hide the HUD and turn on cinema bars under Camera → Director. Also works in replays."));
}

void ReplayPage(Menu& m) {
    m.Title("REPLAY");
    const bool de = S.lang == 1;
    replay::Info ri = replay::Get();
    if (ri.controls)
        m.Info(L("Wiedergabe", "Playback"), F("%s / %s", Clock(ri.count).c_str(), Clock(ri.limit).c_str()).c_str(),
               L("Abgespielte Befehle / Länge der Aufnahme.", "Commands played / length of the recording."));
    else if (ri.race)
        m.Info(L("Aufnahme", "Recording"), F("%s / %s", Clock(ri.count).c_str(), Clock(replay::Records()).c_str()).c_str(),
               L("Das Spiel nimmt in jedem Rennen nur deine Fahrbefehle auf (ca. 30 pro Sekunde) und rechnet Gegner, Cops und Verkehr beim Abspielen neu aus - die Länge hängt also nicht vom Feld ab. Ab Werk passen 12 Minuten hinein, HP2Menu vergrößert den Puffer auf 60 Minuten. Danach geht das Ende verloren, nicht der Anfang.",
                 "The game records only your driving commands (about 30 per second) and re-simulates opponents, cops and traffic on playback, so the length does not depend on the field. Out of the box 12 minutes fit, HP2Menu enlarges the buffer to 60 minutes. After that the end is lost, not the start."));
    else
        m.Info("Status", L("kein Rennen", "no race"));
    if (replay::LastStop() != replay::STOP_NONE)
        m.Info(L("Letzte Wiedergabe", "Last playback"), replay::StopText(de),
               L("Das Replay vergleicht laufend die Position deines Autos mit der Aufnahme und bricht bei der kleinsten Abweichung ab.",
                 "The replay keeps comparing your car's position with the recording and stops at the slightest difference."));

    if (!ri.controls) {
        static double armT = -10.0;
        replay::Why w = replay::CanWatch();
        bool armed = util::Seconds() - armT < 4.0;
        if (m.Action(armed ? L("Sicher? Nochmal drücken", "Sure? Press again") : L("Replay ansehen", "Watch replay"),
                     L("Spielt das laufende Rennen von Anfang an ab - mit dem Replay-Player des Spiels: Strecke zurücksetzen, deine aufgezeichneten Eingaben neu simulieren. Das Rennen wird dabei verlassen und zählt nicht. Am Ende kommt der Rennende-Dialog.",
                       "Plays the current race from the start - with the game's replay player: the track is reset and your recorded inputs are simulated again. The race is left and does not count. At the end comes the end-of-race dialog."),
                     w == replay::OK ? nullptr : replay::WhyText(w, de))) {
            if (w != replay::OK) {
                m.Notify(replay::WhyText(w, de));
            } else if (!armed) {
                armT = util::Seconds();
            } else {
                armT = -10.0;
                if (replay::RequestWatch()) {
                    m.Close();
                    m.Notify(L("Replay startet...", "Starting replay..."));
                }
            }
        }
    } else {
        if (m.Action(ri.paused ? L("Weiter", "Resume") : L("Pause", "Pause"), L("Die Pause des Replay-Players (Leertaste).", "The replay player's pause (space).")))
            replay::TogglePause();
        static const char* const kSpeeds[] = {"0.125x", "0.25x", "0.5x", "1x", "2x", "4x"};
        int idx = ri.speedIdx;
        if (m.List(L("Tempo", "Speed"), idx, kSpeeds, 6, L("Die sechs Stufen des Spiels (Pfeil links/rechts).", "The game's six steps (arrow left/right).")))
            replay::SetSpeed(idx);
        m.Sub(L("Kino-Kamera", "Cinema camera"), CinemaPage, nullptr, cinema::Active() ? L("läuft", "running") : nullptr);
        if (m.Action(L("Replay beenden", "End replay"), L("Zurück zum Rennende-Dialog (Esc).", "Back to the end-of-race dialog (Esc).")))
            replay::Eject();
        m.Info(L("Tasten im Spiel", "Game keys"), L("Leertaste · Pfeile · Esc", "Space · arrows · Esc"),
               L("Die Freecam (F7) geht im Replay auch.", "The freecam (F7) works in replays too."));
    }

    if (m.Toggle(L("Replay automatisch wie auf PS2", "Replay automatically like on PS2"), replay::afterRace,
                 L("Nach den Ergebnissen (und dem Speichern des Spiels) läuft das Rennen einmal als Replay mit dem Replay-Player des Spiels, danach kommt wie gewohnt der Rennende-Dialog. Esc beendet es früher. Nur offline mit einem Spieler.",
                   "After the results (and the game's save) the race plays once as a replay with the game's replay player, then the end-of-race dialog comes as usual. Esc ends it early. Offline single player only.")))
        SaveSettings();
    if (replay::afterRace && m.Toggle(L("  mit Kino-Kamera", "  with cinema camera"), g_afterRaceCinema,
                                      L("Die Kino-Kamera (mit deinen Einstellungen) übernimmt im automatischen Replay.", "The cinema camera (with your settings) takes over in the automatic replay.")))
        SaveSettings();

    if (m.Toggle(L("Versteckter Knopf „Zum Replay“", "Hidden \"Quit To Replay\" button"), replay::pauseReplayButton,
                 L("Im Pausemenü des Spiels steckt ein fertiger Knopf „Quit To Replay“, den die Entwickler versteckt haben. An = er bekommt eine eigene Zeile und führt mitten im Rennen direkt ins Replay. Das Spiel gibt ihn nach 30 s Rennzeit frei. Wirkt ab dem nächsten Rennstart.",
                 "The game's pause menu has a finished \"Quit To Replay\" button that the developers hid. On = it gets its own row and takes you straight into the replay in the middle of a race. The game enables it after 30 s of race time. Takes effect from the next race start.")))
        SaveSettings();
    if (!replay::PauseButtonActive() && replay::pauseReplayButton)
        m.Info("Status", L("Hook nicht aktiv (siehe Log)", "hook not active (see log)"));

    m.Section(L("HINWEISE", "NOTES"));
    m.Info(L("Macht Replays kaputt", "Breaks replays"), L("Teleport, Boost, Physik", "teleport, boost, physics"),
           L("Alles, was dein Auto nicht über Lenkung, Gas und Bremse bewegt, fehlt in der Aufnahme: Teleport, Boost, Sprung, Live-Tuning, Schwerkraft, Autotausch, Verkehrsdichte, Cops an/aus, Reparieren. Das Replay bricht dann an dieser Stelle ab.",
             "Anything that moves your car other than steering, throttle and brake is missing from the recording: teleport, boost, jump, live tuning, gravity, car swaps, traffic density, cops on/off, repairs. The replay then stops at that point."));
    m.Info(L("Stört nicht", "Safe"), L("Freecam, HUD, Autopilot", "freecam, HUD, cinema bars, autopilot"),
           L("Nur Bild oder über die normalen Eingaben - der Autopilot fährt über Lenkung, Gas und Bremse und wird mit aufgenommen. Festgefahren drückt er die Reset-Taste des Spiels (auch in der Aufnahme), seine Automatik-Umschaltung spielt das Replay an derselben Stelle nach.",
             "Picture only or through the normal inputs - the autopilot drives with steering, throttle and brake and is recorded too. When stuck it presses the game's reset key (recorded as well); the replay repeats its switch to the automatic gearbox at the same point."));
    m.Info(L("Bricht es ab", "If it stops"), L("Meldung mit Ursache", "message with the cause"),
           L("Hört ein Replay vorzeitig auf, steht auf dem Bildschirm, wann und warum - mit dem letzten Menü-Eingriff davor (z. B. Teleport bei 2:12).",
             "If a replay stops early, the screen says when and why - with the last menu change before it (e.g. teleport at 2:12)."));
}

// ---- camera page, in sections
void SpectateSection(Menu& m, uintptr_t me) {
    m.Section(L("ZUSCHAUEN", "SPECTATE"), L("Einem anderen Auto folgen oder aus dem Polizeihubschrauber zusehen.", "Follow another car or watch from the police helicopter."));
    bool hc = g_heliCam;
    float tmp[3];
    if (m.Toggle(L("Aus dem Hubschrauber", "From the helicopter"), hc,
                 L("Die Kamera hängt unter dem echten Polizeihubschrauber und hält dein Auto im Bild. Geht nur, solange einer fliegt - ruf ihn unter Polizei → Einsatz.",
                   "The camera hangs under the real police helicopter and keeps your car in the picture. Only while one is flying - call it under Police → Dispatch."))) {
        if (!hc) {
            g_heliCam = false;
            StopFreecam();
        } else if (!game::HeliPos(tmp)) {
            m.Notify(L("Kein Hubschrauber in der Luft", "No helicopter in the air"));
        } else if (StartFreecam()) {
            g_heliCam = true, g_heliAimSet = false;
        }
    }
    std::string target = g_spectate >= 0 ? CarLabel(g_spectate) : L("dir", "you");
    m.Info(L("Kamera folgt", "Camera follows"), target.c_str());
    if (g_spectate >= 0 && m.Action(L("Kamera zurück zu mir", "Camera back to me"))) StopSpectating();
    int shown = 0;
    for (int i = 0; i < game::kMaxCars; ++i) {
        uintptr_t c = game::CarAt(i);
        if (!c || i == game::PlayerIndex() || !game::CarActive(c)) continue;
        ++shown;
        float d = Distance(c, me);
        std::string right = (g_spectate == i ? L("aktiv · ", "active · ") : std::string()) + (d >= 0 ? F("%.0f m", d) : std::string());
        if (m.Action(CarLabel(i).c_str(),
                     L("Kamera, HUD und Ton folgen diesem Auto (bei Verkehr nur die Kamera). Die Strecke wird dort geladen - dein Auto steht so lange ohne Straße und blinkt.",
                       "Camera, HUD and sound follow this car (traffic: camera only). The track is loaded there - meanwhile your car has no road and blinks."),
                     right.c_str())) {
            if (g_spectate == i) StopSpectating();
            else if (!Spectate(i)) m.Notify(L("Auto ist gerade nicht auf der Strecke", "This car is not on the track right now"));
        }
    }
    if (!shown) m.Info(L("Autos", "Cars"), L("keine anderen aktiv", "no others active"));
}

void CamPositionsSection(Menu& m) {
    m.Section(L("Gespeicherte Positionen", "SAVED POSITIONS"));
    LoadCamSlots();
    m.Int(L("Speicherplatz", "Slot"), g_camSlotSel, 1, kCamSlots, 1, "%d",
          L("Beim Fliegen: Taste 1-5 springt zur Position, Strg + 1-5 speichert.", "While flying: keys 1-5 jump to the position, Ctrl + 1-5 saves."));
    const CamSlot& c = g_camSlots[g_camSlotSel - 1];
    std::string v = !c.used ? L("leer", "empty")
                    : F(L("Strecke %d%s · FOV %.0f°", "track %d%s · FOV %.0f°"), c.track, c.track == game::TrackIndex() ? L(" (diese)", " (this one)") : "", c.fov);
    m.Info(L("Inhalt", "Contents"), v.c_str());
    if (m.Action(L("Position laden", "Load position"), L("Schaltet die Freecam ein und springt dorthin.", "Turns the freecam on and jumps there.")))
        m.Notify("%s", CamSlotText(CamSlotLoad(g_camSlotSel - 1)));
    if (m.Action(L("Aktuelle Position speichern", "Save current position"), L("Speichert Position, Blickrichtung, Zoom und Rollwinkel.", "Saves position, view direction, zoom and roll.")))
        m.Notify(CamSlotSave(g_camSlotSel - 1) ? L("Gespeichert", "Saved") : L("Erst die Freecam einschalten", "Turn the freecam on first"));
}

void FreecamSection(Menu& m, uintptr_t me) {
    m.Section(L("Freecam anpassen", "FREECAM CONTROLS"));
    m.Float(L("Flugtempo", "Flying speed"), g_fcSpeed, 1.0f, 500.0f, 5.0f, "%.0f m/s", L("Beim Fliegen: + und - ändern das Tempo, Shift ist viermal so schnell, Strg ein Viertel.", "While flying: + and - change the speed, Shift is four times as fast, Ctrl a quarter."));
    m.Float(L("Blickwinkel (FOV)", "Field of view (FOV)"), g_fcFov, 10.0f, 120.0f, 5.0f, "%.0f°", L("Klein = Tele, groß = Weitwinkel. Beim Fliegen: Mausrad.", "Small = long lens, large = wide angle. While flying: mouse wheel."));
    m.Float(L("Rollwinkel", "Roll angle"), g_fcRoll, -180.0f, 180.0f, 5.0f, "%.0f°", L("Kippt das Bild. Beim Fliegen: Q / E, Pad: Steuerkreuz links/rechts.", "Tilts the picture. While flying: Q / E, pad: D-pad left/right."));
    m.Float(L("Nahgrenze", "Near clip"), g_fcNear, 0.02f, 5.0f, 0.02f, "%.2f m",
            F(L("Alles, was näher an der Kamera ist, wird weggeschnitten. Klein = bis ins Cockpit fliegen; zu klein lässt weit entfernte Flächen flimmern. Spielkamera: %.2f m.",
                "Anything closer to the camera is cut away. Small = fly right into the cockpit; too small makes distant surfaces flicker. Game camera: %.2f m."),
              g_fcGameNear).c_str());
    if (g_freecam) {
        float wp[3];
        FcWorldPos(wp);
        m.Info(L("Position", "Position"), F("%.0f / %.0f / %.0f%s", wp[0], wp[1], wp[2], g_ccCar ? L(" · am Auto", " · on the car") : "").c_str(),
               L("X, Y (Höhe) und Z. Die Strecke wird nur rund um dein Auto geladen - weit weg fliegst du ins Leere.",
                 "X, Y (height) and Z. The track is only loaded around your car - far away you fly into the void."));
        if (m.Action(L("Zurück zur Spielkamera", "Back to the game camera"), L("Setzt die Freecam dorthin, wo die normale Kamera gerade ist.", "Moves the freecam to where the normal camera is.")))
        { PathStop(); FcFromGameCamera(); g_fcRoll = 0.0f; g_ccOrbit = 0.0f; }
        if (m.Action(L("Mein Auto hierher setzen", "Put my car here"),
                     L("Setzt dein Auto unter die Kamera auf die Straße. Geht nur, wo ein Streckenabschnitt geladen ist.", "Puts your car on the road below the camera. Only works where a track section is loaded."))) {
            game::Placement p;
            float wp2[3];
            if (FcWorldPos(wp2) && game::GetPlacement(me, p)) {
                p.pos[0] = wp2[0], p.pos[2] = wp2[2];
                m.Notify(WarpText(game::WarpCar(me, p, true, -1, 1.0f, true)));
            }
        }
    }
}

void PhotoSettingsSection(Menu& m) {
    m.Section(L("FOTO-EINSTELLUNGEN", "PHOTO SETTINGS"));
    const char* modes[] = {L("Fotomodus", "photo mode"), L("nur Freecam", "freecam only")};
    bool ch = m.List(F(L("Taste %s startet", "Key %s starts"), KeyName(S.freecamVk).c_str()).c_str(), g_f7Mode, modes, 2,
                     L("Fotomodus = Kamera plus alles, was hier unten an ist. Nur Freecam = nur die Kamera, der Rest bleibt, wie er ist. Pad: RB + Steuerkreuz rechts.",
                       "Photo mode = the camera plus everything switched on below. Freecam only = just the camera, the rest stays as it is. Pad: RB + D-pad right."));
    ch |= m.Toggle(L("Fotomodus: HUD aus", "Photo mode: hide HUD"), g_photoHud);
    ch |= m.Toggle(L("Fotomodus: Kinobalken", "Photo mode: cinema bars"), g_photoBars);
    ch |= m.Toggle(L("Fotomodus: Zeit anhalten", "Photo mode: freeze time"), g_photoTime);
    ch |= m.Toggle(L("Screenshot mit Menü", "Menu in screenshots"), S.shotMenu,
                   L("Der Screenshot zeigt auch dieses Menü und seine Anzeigen - für Bilder vom Menü selbst.", "The screenshot also shows this menu and its panels - for pictures of the menu itself."));
    if (ch) SaveSettings();
    if (m.Action(L("Screenshot-Ordner öffnen", "Open screenshot folder"), (shot::Folder() + L("\nDas Spiel geht dabei in den Hintergrund.", "\nThe game goes to the background.")).c_str()))
        shot::OpenFolder();
}

void CameraPage(Menu& m) {
    m.Title(L("KAMERA & FOTO", "CAMERA & PHOTO"));
    uintptr_t me = game::PlayerCar();
    if (!me) {
        m.Info("Status", L("kein Rennen aktiv", "no race running"), L("Die Kameras gibt es nur im Rennen und im Replay.", "The cameras only exist in a race and in a replay."));
        PhotoSettingsSection(m);
        return;
    }
    std::string key = " (" + KeyName(S.freecamVk) + ")";
    bool ph = g_photo;
    if (m.Toggle((std::string(L("Fotomodus", "Photo mode")) + (g_f7Mode == 0 ? key : "")).c_str(), ph,
                 F(L("Ein Druck für saubere Bilder: Freecam an, HUD aus, Kinobalken an, die Zeit steht. Beim Ausschalten ist alles wieder wie vorher. Beim Fliegen: H HUD, B Balken, T Zeit, %s Bild. Pad: X, Y, B, A. Was dazugehört, stellst du unter Foto-Einstellungen ein.",
                     "One press for clean pictures: freecam on, HUD off, cinema bars on, time stands still. Switching it off puts everything back. While flying: H HUD, B bars, T time, %s picture. Pad: X, Y, B, A. Pick what belongs to it under Photo Settings."),
                   KeyName(S.shotVk).c_str()).c_str()))
        TogglePhoto(m);
    bool fc = g_freecam && !g_photo;
    if (m.Toggle((std::string("Freecam") + (g_f7Mode == 1 ? key : "")).c_str(), fc,
                 L("Nur die freie Kamera, sonst ändert sich nichts. Bei geschlossenem Menü: WASD fliegen, Leertaste/C hoch/runter, rechte Maustaste oder Pfeile umsehen, Mausrad zoomen, Q/E rollen, Shift schnell, Strg langsam. Pad: Sticks fliegen und umsehen, RT/LT hoch/runter, Steuerkreuz zoomen und rollen.",
                   "Just the free camera, nothing else changes. With the menu closed: WASD fly, Space/C up/down, right mouse button or arrows look, wheel zoom, Q/E roll, Shift fast, Ctrl slow. Pad: sticks fly and look, RT/LT up/down, D-pad zoom and roll."))) {
        if (g_photo) PhotoRestore();  // photo mode -> plain freecam: the camera keeps flying
        else ToggleFreecam(m);
    }
    m.Sub(L("Kino-Kamera", "Cinema camera"), CinemaPage,
          L("Wie eine TV-Übertragung: Kameras stehen neben der Straße, folgen dem Auto und schneiden zur nächsten. Auch im Replay.",
            "Like a TV broadcast: cameras stand beside the road, follow the car and cut to the next one. Also in replays."),
          cinema::Active() ? L("läuft", "running") : nullptr);
    m.Sub(L("Auto-Kamera", "Car camera"), CarCamPage,
          L("Kamera fest am Auto: Verfolger, Rad, Front, Seite, Dach, Heli, Kreisen - oder jede Freecam-Position anheften.",
            "Camera stuck to the car: chase, wheel, front, side, roof, heli, orbit - or attach any freecam spot."),
          g_freecam && g_ccCar ? CcName(g_ccMode) : nullptr);
    m.Sub(L("Kamerafahrt", "Camera path"), PathPage,
          L("Keyframes setzen und die Kamera weich hindurchfliegen lassen - für Trailer-Shots.", "Set keyframes and let the camera glide through them - for trailer shots."),
          g_pathPlay ? L("läuft", "running") : g_path.keys.empty() ? nullptr : F("%d", (int)g_path.keys.size()).c_str());
    m.Toggle(L("HUD ausblenden (H)", "Hide HUD (H)"), g_hideHud,
             L("Blendet Tacho, Karte und Rundenzeit des Spiels aus und die Statuszeilen dieses Menüs. Die Taste H gilt beim Fliegen.",
               "Hides the game's speedometer, map and lap times and this menu's status lines. The H key works while flying."));
    m.Toggle(L("Kinobalken (B)", "Cinema bars (B)"), g_letterbox,
             L("Die schwarzen Balken des Spiels aus seinen Zwischensequenzen. Die Taste B gilt beim Fliegen.", "The game's own black bars from its cutscenes. The B key works while flying."));
    bool fz = TimeFrozen();
    if (m.Toggle(L("Zeit anhalten (T)", "Freeze time (T)"), fz,
                 L("Alles steht still, solange die Freecam fliegt. Im Replay hält es die Wiedergabe an. Die Taste T gilt beim Fliegen.",
                   "Everything stands still while the freecam is flying. In a replay it pauses the playback. The T key works while flying.")))
        FreezeTime(fz);
    if (m.Action(F(L("Screenshot (%s)", "Screenshot (%s)"), KeyName(S.shotVk).c_str()).c_str(),
                 L("Speichert das nächste Bild als PNG in voller Auflösung, ohne dieses Menü. Pad: RB + Steuerkreuz runter.",
                   "Saves the next frame as a full-resolution PNG, without this menu. Pad: RB + D-pad down.")))
        TakeShot();
    SpectateSection(m, me);
    CamPositionsSection(m);
    FreecamSection(m, me);
    PhotoSettingsSection(m);
}

// ------------------------------------------------------------------------------ profile
// Documents\EA Games\Need For Speed Hot Pursuit 2 (shell32 loaded at runtime, the build links no shell libs)
std::string ProfileDir() {
    typedef HRESULT(WINAPI * GetFolderFn)(HWND, int, HANDLE, DWORD, LPSTR);
    static GetFolderFn fn = nullptr;
    if (!fn) {
        HMODULE sh = LoadLibraryA("shell32.dll");
        if (sh) fn = (GetFolderFn)GetProcAddress(sh, "SHGetFolderPathA");
    }
    char docs[MAX_PATH] = {};
    if (!fn || FAILED(fn(nullptr, 0x0005 /* CSIDL_PERSONAL */, nullptr, 0, docs))) return std::string();
    return std::string(docs) + "\\EA Games\\Need For Speed Hot Pursuit 2";
}

// copies every .sav into <profile dir>\HP2Menu-Backup\<name>_<date>_<time>.sav; returns the count, -1 on error
int BackupProfiles() {
    std::string dir = ProfileDir();
    if (dir.empty()) return -1;
    std::string bdir = dir + "\\HP2Menu-Backup";
    CreateDirectoryA(bdir.c_str(), nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[32];
    sprintf_s(stamp, "%04d%02d%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*.sav").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        util::Log("Profil-Sicherung: keine .sav in %s", dir.c_str());
        return 0;
    }
    int n = 0, bad = 0;
    do {
        std::string name = fd.cFileName;
        std::string base = name.substr(0, name.size() - 4);
        std::string dst = bdir + "\\" + base + "_" + stamp + ".sav";
        if (CopyFileA((dir + "\\" + name).c_str(), dst.c_str(), TRUE)) ++n;
        else ++bad;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    util::Log("Profil-Sicherung: %d Datei(en) nach %s%s", n, bdir.c_str(), bad ? " (Fehler bei manchen)" : "");
    return bad ? -1 : n;
}

// backups of one profile, newest first: file names "<name>_YYYYMMDD_HHMMSS.sav" in HP2Menu-Backup
std::vector<std::string> ProfileBackups(const std::string& name) {
    std::vector<std::string> out;
    std::string dir = ProfileDir();
    if (dir.empty() || name.empty()) return out;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\HP2Menu-Backup\\" + name + "_*.sav").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        std::string f = fd.cFileName;
        if (f.size() == name.size() + 1 + 15 + 4) out.push_back(f);  // exactly one stamp, not another profile's prefix
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return a > b; });
    return out;
}

std::string BackupLabel(const std::string& file, size_t nameLen) {
    const char* t = file.c_str() + nameLen + 1;  // YYYYMMDD_HHMMSS
    return F("%.2s.%.2s.%.4s  %.2s:%.2s:%.2s", t + 6, t + 4, t, t + 9, t + 11, t + 13);
}

bool g_profBackedUp = false;
bool g_profDirty = false;  // changed in memory, not written by us or the game yet
bool g_allCopCars = false; // every cop car selectable in every cop event (re-applied each frame)

// the first change of a session backs up all profiles; nothing is written if that fails
bool ProfileBackupOnce(Menu& m) {
    if (g_profBackedUp) return true;
    if (BackupProfiles() < 0) {
        m.Notify(L("Sicherung fehlgeschlagen - nichts geändert", "Backup failed - nothing changed"));
        return false;
    }
    g_profBackedUp = true;
    return true;
}

void ProfilePage(Menu& m) {
    m.Title(L("PROFIL", "PROFILE"));
    game::ProfileInfo p = game::GetProfile();
    if (!p.ok) {
        m.Info("Status", L("Spiel noch nicht bereit", "Game not ready yet"));
        return;
    }
    const char* saveNote = L("Das Menü ändert das geladene Profil im Speicher. Auf die Platte kommt es, wenn das Spiel speichert: automatisch nach dem nächsten Rennen oder im Hauptmenü über Profil speichern. Vor der ersten Änderung sichert das Menü alle .sav nach Dokumente\\EA Games\\Need For Speed Hot Pursuit 2\\HP2Menu-Backup.",
                             "The menu changes the loaded profile in memory. It reaches the disk when the game saves: automatically after the next race, or via save profile in the main menu. Before the first change the menu backs up every .sav to Documents\\EA Games\\Need For Speed Hot Pursuit 2\\HP2Menu-Backup.");
    m.Info(L("Profil", "Profile"), p.name[0] ? p.name : L("(keins geladen)", "(none loaded)"), saveNote);

    m.Section(L("NFS-PUNKTE", "NFS POINTS"));
    int pts = p.points;
    if (m.Int(L("NFS-Punkte", "NFS points"), pts, 0, 99999999, 1000, "%d",
              L("Mit Punkten kaufst du im Spiel Autos und Strecken. Links/Rechts ändert um 1000, mit Shift um 10.000.",
                "Points buy cars and tracks in the game. Left/right changes by 1000, with Shift by 10,000.")) &&
        ProfileBackupOnce(m)) {
        game::SetProfilePoints(pts);
        g_profDirty = true;
    }
    if (m.Action(L("+100.000 Punkte", "+100,000 points")) && ProfileBackupOnce(m)) {
        game::SetProfilePoints(p.points > 99899999 ? 99999999 : p.points + 100000);
        g_profDirty = true;
        m.Notify(L("+100.000 Punkte", "+100,000 points"));
    }
    if (m.Action(L("Auf 10 Millionen setzen", "Set to 10 million")) && ProfileBackupOnce(m)) {
        game::SetProfilePoints(10000000);
        g_profDirty = true;
        m.Notify(L("10.000.000 Punkte", "10,000,000 points"));
    }

    m.Section(L("FREISCHALTEN", "UNLOCK"));
    m.Info(L("Autos frei", "Cars unlocked"), F("%d / %d", p.carsUnlocked, p.cars).c_str(),
           L("Die Sportwagen der Autoauswahl (ohne Verkehr und ohne den Crown Victoria, den es nur als Cop gibt).",
             "The sports cars of the car select (no traffic, no Crown Victoria, which is cop only)."));
    m.Info(L("NFS-Editionen frei", "NFS editions unlocked"), F("%d / %d", p.nfsUnlocked, p.nfsCars).c_str(),
           L("Die Sonderversionen mit NFS-Lackierung und eigenen Fahrwerten. Im Profil eigene Einträge (Auto-ID 38 + Modell).",
             "The special versions with NFS paint and their own handling. Separate profile entries (car id 38 + model)."));
    m.Info(L("Cop-Wagen frei", "Cop cars unlocked"), F("%d / %d", p.copUnlocked, p.copCars).c_str(),
           L("Die Polizeiversionen (Auto-ID 62 + Modell). Welche davon ein Cop-Event anbietet, legt das Event selbst fest - siehe Schalter unten.",
             "The police versions (car id 62 + model). Which of them a cop event offers is up to the event - see the switch below."));
    if (m.Action(L("Alle Autos freischalten", "Unlock all cars"),
                 L("Setzt für jedes Auto, jede NFS-Edition und jeden Cop-Wagen das Gekauft-Flag, genau wie ein Kauf mit Punkten (ohne Punkte abzuziehen).",
                   "Sets the bought flag of every car, NFS edition and cop car, exactly like buying it with points (without spending any).")) &&
        ProfileBackupOnce(m)) {
        int n = game::UnlockAllCars();
        if (n > 0) g_profDirty = true;
        m.Notify(n < 0 ? L("Ging nicht", "Failed") : n == 0 ? L("Schon alle frei", "All unlocked already") : F(L("%d Autos freigeschaltet", "%d cars unlocked"), n).c_str());
    }
    m.Toggle(L("Alle Cop-Wagen in jedem Event", "All cop cars in every event"), g_allCopCars,
             L("Jedes Cop-Event erlaubt sonst nur bestimmte Polizeiautos (beim Eventstart gesetzt). An: alle Cop-Wagen sind in der Auswahl wählbar. Wirkt nur, solange der Schalter an ist, nichts davon wird gespeichert.",
               "Each cop event normally allows only certain police cars (set at event start). On: every cop car can be picked. Only while the switch is on, nothing of it is saved."));
    m.Info(L("Strecken frei", "Tracks unlocked"), F("%d / %d", p.tracksUnlocked, p.trackSlots).c_str(),
           L("Strecke x Variante (vier Plätze pro Strecke, nicht jede Strecke nutzt alle).", "Track x variant (four slots per track, not every track uses all)."));
    if (m.Action(L("Alle Strecken freischalten", "Unlock all tracks"),
                 L("Setzt die Gekauft-Flags aller Strecken und Varianten.", "Sets the bought flags of all tracks and variants.")) &&
        ProfileBackupOnce(m)) {
        int n = game::UnlockAllTracks();
        if (n > 0) g_profDirty = true;
        m.Notify(n < 0 ? L("Ging nicht", "Failed") : n == 0 ? L("Schon alle frei", "All unlocked already") : F(L("%d Strecken-Plätze freigeschaltet", "%d track slots unlocked"), n).c_str());
    }
    {
        bool v = game::GetArg(game::ARG_OPENTREE);
        if (m.Toggle(L("Alle Karriere-Events spielbar", "All career events playable"), v,
                     L("Der Entwickler-Schalter -opentree des Spiels: Der Event-Dialog der Karriere startet dann auch gesperrte Events, statt „gesperrt“ zu melden. Am Profil ändert sich nichts - wer gewinnt, schaltet ganz normal frei. Bleibt gespeichert.",
                       "The game's developer switch -opentree: the career event dialog then starts locked events too instead of saying \"locked\". The profile itself is not changed - winning unlocks things as usual. Stays saved."))) {
            game::SetArg(game::ARG_OPENTREE, v);
            g_openTree = v;
            SaveSettings();
        }
    }

    m.Section(L("SPEICHERN", "SAVE"));
    m.Info("Status", g_profDirty ? L("geändert - noch nicht gespeichert", "changed - not saved yet") : L("nichts offen", "nothing pending"),
           L("Beenden speichert nicht! Entweder hier speichern, ein Rennen zu Ende fahren oder im Spiel Profil speichern.",
             "Quitting does not save! Save here, finish a race, or use save profile in the game."));
    if (m.Action(L("Jetzt speichern", "Save now"),
                 L("Schreibt <Name>.sav mit der Speicherfunktion des Spiels (Prüfsumme inklusive), wie der Auto-Save nach einem Rennen. Vorher wird gesichert.",
                   "Writes <name>.sav with the game's own save function (checksum included), like the auto-save after a race. Backs up first.")) &&
        ProfileBackupOnce(m)) {
        if (game::SaveProfileNow()) {
            g_profDirty = false;
            m.Notify(L("Profil gespeichert", "Profile saved"));
        } else {
            m.Notify(L("Speichern fehlgeschlagen - siehe Log", "Saving failed - see the log"));
        }
    }

    m.Section(L("SICHERUNG", "BACKUP"));
    if (m.Action(L("Profile jetzt sichern", "Back up profiles now"), saveNote)) {
        int n = BackupProfiles();
        if (n >= 0) g_profBackedUp = true;
        m.Notify(n < 0 ? L("Sicherung fehlgeschlagen", "Backup failed") : F(L("%d Profil(e) gesichert", "%d profile(s) backed up"), n).c_str());
    }

    // restore: the current state is backed up first, then the chosen backup is copied over <name>.sav and loaded with
    // the game's own profile load (only in the front end - in a race the game holds the profile in use)
    static std::vector<std::string> list;
    static std::string listFor, armed;
    static double listAt = -10, armedAt = -10;
    double now = util::Seconds();
    std::string name = p.name;
    if (name != listFor || now - listAt > 3.0) list = ProfileBackups(name), listFor = name, listAt = now;
    m.Section(L("WIEDERHERSTELLEN", "RESTORE"));
    bool inRace = game::PlayerCar() != 0 || replay::Get().race;
    if (name.empty()) m.Info("Status", L("kein Profil geladen", "no profile loaded"));
    else if (list.empty()) m.Info(L("Sicherungen", "Backups"), L("keine für dieses Profil", "none for this profile"));
    else if (inRace) m.Info(L("Sicherungen", "Backups"), F(L("%d - nur im Hauptmenü", "%d - main menu only"), (int)list.size()).c_str(),
                            L("Während eines Rennens benutzt das Spiel das Profil, deshalb geht Wiederherstellen nur außerhalb.", "During a race the game uses the profile, so restoring only works outside of one."));
    else {
        int shown = 0;
        for (const std::string& f : list) {
            if (++shown > 12) break;
            bool isArmed = armed == f && now - armedAt < 4.0;
            std::string label = BackupLabel(f, name.size());
            if (!m.Action(label.c_str(),
                          L("Zweimal drücken. Vorher wird der jetzige Stand gesichert, dann wird diese Sicherung zu <Name>.sav und das Spiel lädt sie wie beim Profil laden.",
                            "Press twice. The current state is backed up first, then this backup becomes <name>.sav and the game loads it like its own load profile."),
                          isArmed ? L("nochmal = los", "again = go") : nullptr))
                continue;
            if (!isArmed) {
                armed = f, armedAt = now;
                m.Notify(L("Nochmal drücken zum Wiederherstellen", "Press again to restore"));
                continue;
            }
            armed.clear();
            std::string dir = ProfileDir();
            if (BackupProfiles() < 0) {
                m.Notify(L("Sicherung des jetzigen Stands fehlgeschlagen - nichts geändert", "Backing up the current state failed - nothing changed"));
                break;
            }
            g_profBackedUp = true;
            std::string sav = name + ".sav";
            if (!CopyFileA((dir + "\\HP2Menu-Backup\\" + f).c_str(), (dir + "\\" + sav).c_str(), FALSE)) {
                m.Notify(L("Kopieren fehlgeschlagen - nichts geändert", "Copying failed - nothing changed"));
                break;
            }
            util::Log("Profil: Sicherung %s nach %s zurückkopiert", f.c_str(), sav.c_str());
            if (game::LoadProfileFile(sav.c_str())) {
                g_profDirty = false;
                m.Notify(F(L("Profil vom %s geladen", "Profile from %s loaded"), label.c_str()).c_str());
            } else {
                m.Notify(L("Datei zurückgeschrieben - im Spiel das Profil neu laden", "File restored - load the profile again in the game"));
            }
            listAt = -10;
            break;
        }
    }
}

// ------------------------------------------------------------------------------ garage
std::string GameDir() {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
    std::string s(path, n);
    size_t cut = s.find_last_of("\\/");
    return cut == std::string::npos ? std::string() : s.substr(0, cut + 1);
}

bool CarFileExists(int model, const char* file) {
    const char* folder = game::ModelFolder(model);
    if (!folder) return false;
    std::string p = GameDir() + "Cars\\" + folder + "\\" + file;
    return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// [skin00].. of a car's vehicle.ini, as "0: silver"; cached per model
const std::vector<std::string>& SkinNames(int model) {
    static std::vector<std::string> cache[64];
    static bool loaded[64] = {};
    static std::vector<std::string> none;
    if (model < 0 || model >= 64) return none;
    if (!loaded[model]) {
        loaded[model] = true;
        const char* folder = game::ModelFolder(model);
        if (folder) {
            std::string ini = GameDir() + "Cars\\" + folder + "\\vehicle.ini";
            for (int k = 0; k < 16; ++k) {
                char sec[16], col[64] = {};
                sprintf_s(sec, "skin%02d", k);
                if (!GetPrivateProfileStringA(sec, "color_id", "", col, sizeof(col), ini.c_str())) {
                    char spec[8] = {};
                    if (!GetPrivateProfileStringA(sec, "specular_red", "", spec, sizeof(spec), ini.c_str())) break;
                    strcpy_s(col, "?");
                }
                cache[model].push_back(F("%d: %s", k + 1, col));
            }
        }
    }
    return cache[model];
}

// [skincop] (police livery, skin 15) and [skinhp] (Hot Pursuit paint, skin 16 - also loads car_hp.ini)
bool HasSkinSection(int model, const char* sec) {
    const char* folder = game::ModelFolder(model);
    if (!folder) return false;
    std::string ini = GameDir() + "Cars\\" + folder + "\\vehicle.ini";
    char keys[256] = {};
    return GetPrivateProfileStringA(sec, nullptr, "", keys, sizeof(keys), ini.c_str()) > 0;
}

bool HasCopSkin(int model) {
    static int8_t cache[64];
    static bool init = false;
    if (!init) { memset(cache, -1, sizeof cache); init = true; }
    if (model < 0 || model >= 64) return false;
    if (cache[model] < 0) cache[model] = HasSkinSection(model, "skincop") ? 1 : 0;
    return cache[model] == 1;
}

bool HasHPSkin(int model) {
    static int8_t cache[64];
    static bool init = false;
    if (!init) { memset(cache, -1, sizeof cache); init = true; }
    if (model < 0 || model >= 64) return false;
    if (cache[model] < 0) cache[model] = HasSkinSection(model, "skinhp") && CarFileExists(model, "car_hp.ini") ? 1 : 0;
    return cache[model] == 1;
}

std::string ModelLabel(int id) {
    const char* n = game::ModelName(id);
    std::string s = n ? n : (game::ModelFolder(id) ? game::ModelFolder(id) : F("#%d", id));
    if (id >= game::kSportsModels) s += L(" (Verkehr)", " (traffic)");
    return s;
}

// Builds a List() over: Original, [Random], models 0..count-1
bool ModelList(Menu& m, const char* label, int& value, int count, bool random, const char* desc) {
    static std::vector<std::string> labels;
    static std::vector<const char*> ptrs;
    labels.clear();
    labels.push_back(L("Original", "Original"));
    if (random) labels.push_back(L("Zufall", "Random"));
    for (int i = 0; i < count; ++i) labels.push_back(ModelLabel(i));
    ptrs.clear();
    for (auto& l : labels) ptrs.push_back(l.c_str());
    int base = random ? 2 : 1;
    int idx = value == GARAGE_ORIGINAL ? 0 : value == GARAGE_RANDOM ? 1 : value + base;
    if (idx < 0 || idx >= (int)ptrs.size()) idx = 0;
    bool changed = m.List(label, idx, ptrs.data(), (int)ptrs.size(), desc);
    value = idx == 0 ? GARAGE_ORIGINAL : (random && idx == 1) ? GARAGE_RANDOM : idx - base;
    return changed;
}

void GaragePage(Menu& m) {
    m.Title("GARAGE");
    m.Info(L("Wirkt ab", "Applies from"), L("nächstem neuen Rennen", "next new race"),
           L("Die Auswahl wird kurz vor AISystem::InitializeRace in die Startaufstellung geschrieben. Ein Neustart aus dem Pausenmenü baut die Autos nicht neu - dafür einmal zurück ins Hauptmenü.",
             "The choice is written into the race slots right before AISystem::InitializeRace. A restart from the pause menu does not rebuild the cars - go back to the main menu once."));
    int count = game::ModelCount();
    if (count <= 0) {
        m.Info("Status", L("Auto-Tabelle nicht gefunden", "car table not found"));
        return;
    }
    m.Toggle(L("Cop-Fahrer in allen Autos", "Cop driver in every car"), g_copDriver,
             L("Im Cockpit sitzt der Polizist statt des Rennfahrers. Gilt für Autos, die danach gebaut werden.",
               "The police officer sits in the cockpit instead of the racer. Applies to cars built afterwards."));
    m.Section(L("DEIN AUTO", "YOUR CAR"));
    if (ModelList(m, L("Auto", "Car"), g_myModel, count, true,
                  L("Jedes Auto aus cars.ini - auch Verkehrsautos wie Bus oder Taxi (experimentell, die haben nur car.ini).",
                    "Any car from cars.ini - including traffic like the bus or taxi (experimental, they only have car.ini).")))
        g_mySkin = GARAGE_ORIGINAL;

    int effModel = g_myModel >= 0 ? g_myModel : game::CarModel(game::PlayerIndex());
    std::vector<const char*> skins = {L("Original", "Original")};
    std::vector<int> skinIds = {GARAGE_ORIGINAL};
    if (g_myModel != GARAGE_RANDOM && effModel >= 0) {
        const auto& names = SkinNames(effModel);
        for (size_t k = 0; k < names.size(); ++k) {
            skins.push_back(names[k].c_str());
            skinIds.push_back((int)k);
        }
    }
    bool anyModel = g_myModel == GARAGE_RANDOM;
    if (anyModel || (effModel >= 0 && HasCopSkin(effModel))) {
        skins.push_back(L("Polizei-Lackierung", "Police livery"));
        skinIds.push_back(game::kSkinCop);
    }
    if (anyModel || (effModel >= 0 && HasHPSkin(effModel))) {
        skins.push_back(L("Hot-Pursuit-Lackierung", "Hot Pursuit paint"));
        skinIds.push_back(game::kSkinHP);
    }
    int si = 0;
    for (size_t k = 0; k < skinIds.size(); ++k)
        if (skinIds[k] == g_mySkin) si = (int)k;
    if (m.List(L("Lackierung", "Paint"), si, skins.data(), (int)skins.size(),
               L("Die Lackierungen aus vehicle.ini ([skin00]...). Polizei = [skincop], gibt es nur bei 10 Autos (z. B. Diablo, Murciélago, M5, Corvette). Hot Pursuit = [skinhp], lädt dazu das Fahrwerk aus car_hp.ini. Bei Zufall nur, wenn das gewürfelte Auto sie hat.",
                 "The paint jobs from vehicle.ini ([skin00]...). Police = [skincop], only 10 cars have it (e.g. Diablo, Murciélago, M5, Corvette). Hot Pursuit = [skinhp], also loads the car_hp.ini handling. With Random only if the picked car has it.")))
        g_mySkin = skinIds[si];

    m.Section(L("CUT-CONTENT", "CUT CONTENT"));
    {
        struct { int bit; const char* de; const char* en; const char* repDe; const char* repEn; } kCutUi[] = {
            {game::CUT_AMBULANCE, "Krankenwagen", "Ambulance", "Minivan", "minivan"},
            {game::CUT_FIRETRUCK, "Feuerwehr", "Fire truck", "Lieferwagen", "delivery truck"},
            {game::CUT_SCHOOLBUS, "Schulbus", "School bus", "Bus", "bus"},
        };
        unsigned inst = game::CutContentMask();
        for (auto& c : kCutUi) {
            bool on = (S.cutContent & c.bit) != 0;
            bool live = (inst & c.bit) != 0;
            const char* state = live ? (game::CutContentLoaded(c.bit) ? L("aktiv", "active") : L("geladen?", "loaded?"))
                                     : on ? L("nach Neustart", "after restart") : nullptr;
            std::string desc = F(L("Fertige, aber ungenutzte Fahrzeugdaten im Ordner Cars. Ersetzt im Verkehr den %s (Modell aus cars.ini, Ordner wird umgebogen). In 'Dein Auto' steht es dann an dessen Stelle - selbst fahren geht auch. Wirkt erst nach einem Neustart des Spiels, weil es die Fahrzeugliste nur beim Start liest.",
                                   "Finished but unused vehicle data in the Cars folder. Replaces the %s in traffic (its folder gets redirected). 'Your car' then lists it in that place - you can drive it too. Takes effect after restarting the game, it reads the car list only at start."),
                                 S.lang == 1 ? c.repDe : c.repEn);
            if (m.Toggle(F("%s%s%s", L(c.de, c.en), state ? "  ·  " : "", state ? state : "").c_str(), on, desc.c_str())) {
                S.cutContent = on ? (S.cutContent | c.bit) : (S.cutContent & ~c.bit);
                SaveSettings();
                m.Notify(on == live ? L("Wieder wie beim Start", "Back to how it started") : L("Gespeichert - wirkt nach Neustart des Spiels", "Saved - takes effect after restarting the game"));
            }
        }
    }

    m.Section(L("ANDERE", "OTHERS"));
    ModelList(m, L("Cops fahren", "Cops drive"), g_copModel, game::kSportsModels < count ? game::kSportsModels : count, true,
              L("Ersetzt das Modell aller Cops. Nur Sportwagen - nur die haben car_cop.ini.", "Replaces the model of all cops. Sports cars only - only they have car_cop.ini."));
    ModelList(m, L("Gegner fahren", "Racers drive"), g_racerModel, game::kSportsModels < count ? game::kSportsModels : count, true,
              L("Ersetzt das Modell aller KI-Gegner. Nur Sportwagen mit eigener Lackierung - die Crown Victoria (nur Polizei) wird übersprungen, sie lässt das Spiel abstürzen.",
                "Replaces the model of all AI racers. Sports cars with own paint only - the Crown Victoria (police only) is skipped, it crashes the game."));
    m.EndSection();
    if (m.Action(L("Alles auf Original", "Reset all to original"))) {
        g_myModel = g_mySkin = g_copModel = g_racerModel = GARAGE_ORIGINAL;
        m.Notify(L("Garage zurückgesetzt", "Garage reset"));
    }
}

// AI racers pick a paint with VehicleInfoManager::SelectRacerSkin 0x430650. For a model without racer paint
// (the Ford Crown Victoria, a cop-only car) it finds no entry and returns a random paint of another car; such an
// opponent crashes the game.
bool RacerSafe(int model) { return !SkinNames(model).empty(); }

int PickModel(int choice, int sportsOnly, bool racer = false) {
    if (choice == GARAGE_RANDOM) {
        for (int tries = 0; tries < 50; ++tries) {
            int m = rand() % game::kSportsModels;
            if (!racer || RacerSafe(m)) return m;
        }
        return -1;
    }
    if (racer && choice >= 0 && !RacerSafe(choice)) return -1;
    int count = game::ModelCount();
    int limit = sportsOnly ? (game::kSportsModels < count ? game::kSportsModels : count) : count;
    return (choice >= 0 && choice < limit) ? choice : -1;
}

void SetSlot(int i, int off, int value, const char* what) {
    uintptr_t s = game::Slot(i);
    int old = util::ReadOr<int>(s + off, -1);
    if (!s || value < 0 || old == value) return;
    util::Write<int>(s + off, value);
    util::Log("Garage: Slot %d %s %d -> %d", i, what, old, value);
}

// Safety net, also without any garage choice: the game itself rolled the bus (a traffic car) for a random
// opponent. AI racers load carracer.ini and cops car_cop.ini (CarSpec::OpenPhysicsIni 0x422BD0) - traffic cars
// have neither, their physics stay empty (RedLine 0) and the engine sound (0x51B0F0) divides by zero once
// you get close. Such a slot gets a sports car that has the file.
void GuardSlotModel(int i, bool cop) {
    uintptr_t s = game::Slot(i);
    int model = util::ReadOr<int>(s + game::SLOT_MODEL, -1);
    const char* need = cop ? "car_cop.ini" : "carracer.ini";
    if (!s || model < 0 || (CarFileExists(model, need) && (cop || RacerSafe(model)))) return;
    for (int tries = 0; tries < 100; ++tries) {
        int m = rand() % game::kSportsModels;
        if (!CarFileExists(m, need) || (!cop && !RacerSafe(m))) continue;
        util::Log("Garage-Schutz: Slot %d hat Modell %d ohne %s - ersetzt", i, model, need);
        SetSlot(i, game::SLOT_MODEL, m, cop ? "Cop-Modell" : "Gegner-Modell");
        int skin = util::ReadOr<int>(s + game::SLOT_SKIN, 0);
        if (skin == game::kSkinCop || skin == game::kSkinHP) SetSlot(i, game::SLOT_SKIN, 0, "Lackierung");
        return;
    }
}

void ApplyGarage() {
    uintptr_t gr = game::Sub(game::GAME_GAMERULES);
    if (!gr) return;
    int slots = util::ReadOr<int>(gr + game::GR_SLOTCOUNT, 0);
    for (int i = 0; i < slots && i < game::kMaxCars; ++i) {
        uintptr_t s = game::Slot(i);
        bool human = util::ReadOr<int>(s + game::SLOT_HUMAN, 0) != 0;
        bool net = util::ReadOr<int>(s + game::SLOT_NET, 0) != 0;
        bool cop = util::ReadOr<int>(s + game::SLOT_COP, 0) != 0;
        if (net) continue;
        if (cop) {
            SetSlot(i, game::SLOT_MODEL, PickModel(g_copModel, 1), "Cop-Modell");
            GuardSlotModel(i, true);
        } else if (human) {
            int model = PickModel(g_myModel, 0);
            SetSlot(i, game::SLOT_MODEL, model, "Modell");
            int finalModel = util::ReadOr<int>(s + game::SLOT_MODEL, -1);
            // 15 = [skincop], 16 = [skinhp] + car_hp.ini (FUN_00433010 / CarManager::LoadCar). A missing texture
            // falls back to paint 0, a missing car_hp.ini would be fatal - so both are checked per model.
            auto fits = [&](int sk) { return sk != game::kSkinCop && sk != game::kSkinHP ? true
                                             : sk == game::kSkinCop ? HasCopSkin(finalModel) : HasHPSkin(finalModel); };
            int skin = g_mySkin;
            if (!fits(skin)) skin = GARAGE_ORIGINAL;
            if (model >= 0 && skin == GARAGE_ORIGINAL && !fits(util::ReadOr<int>(s + game::SLOT_SKIN, 0)))
                skin = 0;  // the slot's own skin 15/16 does not exist on the new model
            SetSlot(i, game::SLOT_SKIN, skin, "Lackierung");
        } else {
            SetSlot(i, game::SLOT_MODEL, PickModel(g_racerModel, 1, true), "Gegner-Modell");
            GuardSlotModel(i, false);
        }
    }
}

const char* DriveName(int driven) {  // bit per wheel, 0/1 front, 2/3 rear
    bool f = (driven & 3) != 0, r = (driven & 0xC) != 0;
    return f && r ? L("Allrad", "AWD") : f ? L("Frontantrieb", "FWD") : L("Heckantrieb", "RWD");
}

void PhysNoCar(Menu& m, uintptr_t car) {
    if (!car) m.Info("Status", L("kein Rennen aktiv - Werte gelten ab dem nächsten Auto", "no race running - values apply to the next car"));
    else if (replay::Playing()) m.Info("Status", L("Replay läuft - Änderungen warten bis danach", "replay playing - changes wait until it ends"));
}

void PhysEnginePage(Menu& m) {
    m.Title(L("MOTOR", "ENGINE"));
    uintptr_t car = game::PlayerCar();
    PhysNoCar(m, car);
    phys::Cfg& c = phys::cfg;
    m.Float(L("Drehmoment", "Torque"), c.torque, 0.25f, 5.0f, 0.05f, "x%.2f",
            L("Multipliziert jeden Punkt der Drehmomentkurve aus car.ini (25 Werte, alle 500 U/min). Mehr Kraft in jedem Gang. Über x3 experimentell.",
              "Multiplies every point of the car.ini torque curve (25 samples, every 500 rpm). More pull in every gear. Above x3 is experimental."));
    m.Float(L("Antriebskraft", "Drive force"), c.driveForce, 0.25f, 5.0f, 0.05f, "x%.2f",
            L("Faktor auf die Kraft am Getriebeausgang (das Spiel lädt hier immer 1). Wirkt wie mehr Drehmoment, ohne die Motorkurve anzufassen.",
              "Multiplier on the force at the gearbox output (the game always loads 1). Feels like more torque without touching the engine curve."));
    m.Float(L("Schwungmasse", "Flywheel"), c.flywheel, 0.25f, 3.0f, 0.05f, "x%.2f",
            L("Kleiner = der Motor dreht schneller hoch und fällt schneller ab. Größer = träge wie ein Diesel.",
              "Lower = the engine revs up and drops faster. Higher = lazy like a diesel."));
    m.Int(L("Drehzahlgrenze anheben", "Raise rev limit"), c.redlineAdd, 0, 3000, 250, "+%d rpm",
          L("Hebt RedLine an, höchstens bis 11 500 U/min (da endet die Drehmomentkurve des Spiels). Die Automatik dreht die Gänge länger aus.",
            "Raises RedLine, at most to 11,500 rpm (where the game's torque curve ends). The automatic gearbox holds gears longer."));
    if (car) {
        phys::Info i = phys::CarInfo(car);
        if (i.valid) {
            m.Section(L("ORIGINAL (CAR.INI)", "ORIGINAL (CAR.INI)"));
            m.Info(L("Drehmoment max.", "Peak torque"), F("%.0f Nm @ %d rpm", i.peakTorque, i.peakRpm).c_str());
            m.Info(L("Leerlauf / RedLine", "Idle / redline"), F("%d / %d rpm", i.minRpm, i.redline).c_str());
            m.Info(L("Jetzt", "Now"), F("%d rpm, %s %d", i.rpm, L("Gang", "gear"), i.gear).c_str());
        }
    }
}

void PhysGearboxPage(Menu& m) {
    m.Title(L("GETRIEBE & ANTRIEB", "GEARBOX & DRIVE"));
    uintptr_t car = game::PlayerCar();
    PhysNoCar(m, car);
    phys::Cfg& c = phys::cfg;
    m.Toggle(L("Sofort schalten", "Instant shifting"), c.instantShift,
             L("Keine Schaltpause mehr: die Zugkraftunterbrechung beim Gangwechsel fällt weg (GearShiftDelay = 0).",
               "No more shift pause: the loss of drive while changing gear is gone (GearShiftDelay = 0)."));
    static const char* const kDriveDe[] = {"wie im Spiel", "Heckantrieb", "Frontantrieb", "Allrad"};
    static const char* const kDriveEn[] = {"as in game", "Rear wheel drive", "Front wheel drive", "All wheel drive"};
    m.List(L("Antriebsart", "Drive layout"), c.drive, S.lang == 1 ? kDriveDe : kDriveEn, phys::DRIVE_COUNT,
           L("Welche Räder angetrieben werden. Das Spiel kennt alle drei Arten selbst (z. B. der Lamborghini hat Allrad), hier wird nur umgestellt.",
             "Which wheels are driven. The game knows all three layouts itself (the Lamborghini is AWD, for example); this only switches them."));
    m.Float(L("Achsübersetzung", "Final drive"), c.finalDrive, 0.5f, 2.0f, 0.05f, "x%.2f",
            L("Alle Gänge auf einmal: größer = kürzer übersetzt (zieht stärker, weniger Endtempo), kleiner = länger (mehr Endtempo, träger). Schaltpunkte rechnet das Spiel neu.",
              "Every gear at once: higher = shorter (more pull, lower top speed), lower = longer (more top speed, lazier). The game recomputes the shift points."));
    if (c.drive == phys::DRIVE_AWD) {
        float pct = c.awdFront * 100.0f;
        if (m.Float(L("Allrad: Anteil vorne", "AWD: front share"), pct, 10.0f, 90.0f, 5.0f, "%.0f %%",
                    L("Wie viel Kraft an die Vorderachse geht. Wenig = hecklastig und driftfreudig.",
                      "How much drive goes to the front axle. Low = rear-biased and happy to drift.")))
            c.awdFront = pct / 100.0f;
    }
    if (car) {
        phys::Info i = phys::CarInfo(car);
        if (i.valid) {
            m.Section(L("ORIGINAL (CAR.INI)", "ORIGINAL (CAR.INI)"));
            m.Info(L("Antrieb", "Drive"), i.driven == 0xF ? F("%s, %.0f %% %s", DriveName(i.driven), i.frontDrive * 100.0f, L("vorne", "front")).c_str()
                                                         : DriveName(i.driven));
            m.Info(L("Gänge / Schaltpause", "Gears / shift pause"), F("%d / %d ms", i.forwardGears, i.shiftDelay * 1000 / 30).c_str());
            m.Info(L("Achsübersetzung h / v", "Final drive r / f"), F("%.2f / %.2f", i.finalRear, i.finalFront).c_str());
        }
    }
}

void PhysTyrePage(Menu& m) {
    m.Title(L("REIFEN & HAFTUNG", "TYRES & GRIP"));
    PhysNoCar(m, game::PlayerCar());
    phys::Cfg& c = phys::cfg;
    static const char* names[phys::TYRE_TYPES + 1];
    names[0] = L("aus car.ini", "from car.ini");
    for (int t = 0; t < phys::TYRE_TYPES; ++t) names[t + 1] = phys::TyreName(t);
    for (int a = 0; a < 2; ++a) {
        m.Section(a == 0 ? L("VORDERACHSE", "FRONT AXLE") : L("HINTERACHSE", "REAR AXLE"));
        int sel = c.tyre[a] + 1;
        if (m.List(L("Reifentyp", "Tyre type"), sel, names, phys::TYRE_TYPES + 1,
                   L("Die 13 Reifenvorlagen aus der exe (Kurven für Seitenkraft und Rückstellmoment). Alle Autos fahren ab Werk 'High Performance'. Die Regenreifen machen kein Wetter.",
                     "The 13 tyre templates inside the exe (lateral force and aligning curves). Every car ships on 'High Performance'. The rain tyres do not make it rain.")))
            c.tyre[a] = sel - 1;
        m.Float(L("Haftung", "Grip"), c.grip[a], 0.25f, 3.0f, 0.05f, "x%.2f",
                L("PeakFriction: die höchste Haftung des Reifens, bevor er rutscht.", "PeakFriction: the most grip the tyre has before it slides."));
        m.Float(L("Seitenkraft", "Cornering force"), c.force[a], 0.25f, 2.5f, 0.05f, "x%.2f",
                L("ForceScale: wie stark der Reifen in der Kurve zieht. Hinten weniger = das Heck kommt.", "ForceScale: how hard the tyre pulls in a corner. Less at the rear = the tail steps out."));
        m.Float(L("Schräglaufwinkel", "Slip angle"), c.slip[a], 0.25f, 2.0f, 0.05f, "x%.2f",
                L("SlipAngleScale: größer = der Reifen braucht mehr Schräglauf, bis er voll greift (weicher).", "SlipAngleScale: higher = the tyre needs more slip before it grips fully (softer)."));
        m.Float(L("Rückstellmoment", "Aligning torque"), c.align[a], 0.0f, 2.0f, 0.05f, "x%.2f",
                L("AligningMomentScale: wie stark sich das Rad zurück in Fahrtrichtung dreht.", "AligningMomentScale: how strongly the wheel turns back to straight."));
        m.Float(L("Traktion", "Traction"), c.traction[a], 0.1f, 2.5f, 0.05f, "x%.2f",
                L("TractionCoefft: Grip beim Beschleunigen und Bremsen. Weniger = durchdrehende Räder.", "TractionCoefft: grip when accelerating and braking. Less = wheelspin."));
    }
}

void PhysChassisPage(Menu& m) {
    m.Title(L("LENKUNG & FAHRWERK", "STEERING & CHASSIS"));
    uintptr_t car = game::PlayerCar();
    PhysNoCar(m, car);
    phys::Cfg& c = phys::cfg;
    m.Float(L("Lenkgeschwindigkeit", "Steering speed"), c.steerSpeed, 0.25f, 3.0f, 0.05f, "x%.2f",
            L("TurninRamp und TurnoutRamp: wie schnell das Lenkrad einschlägt und zurückkommt.", "TurninRamp and TurnoutRamp: how fast the wheel turns in and comes back."));
    m.Float(L("Lenkung bei Tempo", "Steering at speed"), c.steerHigh, 0.25f, 3.0f, 0.05f, "x%.2f",
            L("DampingLimit: wie viel Lenkeinschlag bei hohem Tempo übrig bleibt. Mehr = spitzer, aber nervöser.",
              "DampingLimit: how much steering lock is left at high speed. More = sharper but twitchier."));
    m.Float(L("Gierträgheit", "Yaw inertia"), c.yaw, 0.3f, 2.0f, 0.05f, "x%.2f",
            L("YawInertiaFactor: kleiner = das Auto dreht schneller um die Hochachse (wendig, driftet leichter).",
              "YawInertiaFactor: lower = the car rotates faster around its vertical axis (agile, drifts more easily)."));
    m.Section(L("FAHRWERK", "SUSPENSION"));
    m.Toggle(L("Stabilisatoren setzen", "Set anti-roll bars"), c.antiRollOn,
             L("Schreibt die Stabilisatoren live (wirkt sofort). Ab Werk sind sie auf dem PC durch einen Fehler des Laders 0 - die Kurvenkräfte kippen die Karosserie voll zur Seite, daher das schwammige Wasserkanister-Gefühl.",
               "Writes the anti-roll bars live (instant). On PC a loader bug leaves them at 0 - the cornering forces lean the body fully, hence the spongy water-tank feel."));
    if (c.antiRollOn) {
        m.Float(L("Stabi vorne", "Anti-roll front"), c.antiRoll[0], 0.0f, 0.95f, 0.05f, "%.2f",
                L("Anteil des Wankmoments, den der Stabi wegnimmt (car.ini-Werte liegen bei 0,7-0,9).", "Share of the roll moment the bar takes away (car.ini values are 0.7-0.9)."));
        m.Float(L("Stabi hinten", "Anti-roll rear"), c.antiRoll[1], 0.0f, 0.95f, 0.05f, "%.2f",
                L("Hinten mehr als vorne = das Heck wird lebhafter.", "More at the rear than the front = livelier tail."));
    }
    m.Float(L("Rollsteifigkeit", "Roll stiffness"), c.roll, 0.5f, 3.0f, 0.05f, "x%.2f",
            L("Federhärte gegen Wanken und Nicken (FrontRollStiffness/RearRollStiffness). Zu weiche Werte lehnt das Menü ab.",
              "Spring rate against roll and pitch (Front/RearRollStiffness). The menu rejects values that are too soft."));
    m.Float(L("Dämpfer", "Dampers"), c.damper, 0.5f, 3.0f, 0.05f, "x%.2f",
            L("Mehr = die Karosserie schwingt nicht nach, sondern steht sofort.", "More = the body stops at once instead of bouncing on."));
    m.Float(L("Schwerpunkthöhe", "Centre of gravity"), c.cog, 0.5f, 1.5f, 0.05f, "x%.2f",
            L("HeightOfGravity: tiefer = weniger Gewichtsverlagerung beim Bremsen, Gasgeben und in Kurven.",
              "HeightOfGravity: lower = less weight transfer under braking, throttle and in corners."));

    m.Section(L("SPIELFEHLER", "GAME BUG"));
    bool fix = phys::ChassisFix();
    if (m.Toggle(L("AntiDive/AntiSquat reparieren", "Repair AntiDive/AntiSquat"), fix,
                 L("Der PC-Lader schreibt die Stabilisator-Werte über AntiDive und AntiSquat, die eigentlichen Stabilisator-Felder bleiben 0. Der Fix lädt beides an die richtige Stelle: Das Auto lehnt sich in Kurven viel weniger zur Seite (Wankmoment nur noch 15-25 %), dafür nickt die Nase beim Bremsen und Gasgeben mehr. Gilt ab dem nächsten geladenen Auto (Rennen neu starten), auch für KI und Cops.",
                   "The PC loader writes the anti-roll values over AntiDive and AntiSquat and leaves the real anti-roll fields at 0. The fix loads both where they belong: the car leans far less in corners (roll moment only 15-25 %), but the nose dips more under braking and throttle. Applies from the next loaded car (restart the race), AI and cops too.")))
        m.Notify(phys::SetChassisFix(fix) ? (fix ? L("Fix an - Rennen neu starten", "Fix on - restart the race") : L("Fix aus - Rennen neu starten", "Fix off - restart the race"))
                                          : L("Ging nicht (andere exe?)", "Failed (different exe?)"));
    if (car) {
        phys::Info i = phys::CarInfo(car);
        m.Info("AntiDive / AntiSquat", F("%.3f / %.3f", i.antiDive, i.antiSquat).c_str());
        m.Info(L("Stabilisator v / h", "Anti-roll f / r"), F("%.3f / %.3f", i.antiRollF, i.antiRollR).c_str());
    }
}

void PhysBrakePage(Menu& m) {
    m.Title(L("BREMSEN", "BRAKES"));
    uintptr_t car = game::PlayerCar();
    PhysNoCar(m, car);
    phys::Cfg& c = phys::cfg;
    m.Float(L("Bremskraft", "Brake force"), c.brake, 0.25f, 3.0f, 0.05f, "x%.2f",
            L("Vergrößert die Bremsscheiben (das Spiel rechnet die Bremskraft aus dem Durchmesser zum Quadrat).",
              "Enlarges the brake discs (the game derives brake torque from the diameter squared)."));
    static const char* const kAbsDe[] = {"wie im Spiel", "an", "aus"};
    static const char* const kAbsEn[] = {"as in game", "on", "off"};
    m.List("ABS", c.abs, S.lang == 1 ? kAbsDe : kAbsEn, phys::ABS_COUNT,
           L("Das ABS des Spiels pro Achse. Aus = die Räder blockieren beim Vollbremsen.", "The game's own ABS per axle. Off = the wheels lock under hard braking."));
    m.Float(L("Handbremse", "Handbrake"), c.handbrake, 0.0f, 3.0f, 0.05f, "x%.2f",
            L("Stärke der Handbremse. Mehr = das Heck kommt beim Ziehen sofort.", "Handbrake strength. More = the tail comes round at once."));
    if (car) {
        phys::Info i = phys::CarInfo(car);
        if (i.valid) {
            m.Section(L("ORIGINAL (CAR.INI)", "ORIGINAL (CAR.INI)"));
            m.Info(L("Scheiben v / h", "Discs f / r"), F("%.0f / %.0f mm", i.brakeF * 1000.0f, i.brakeR * 1000.0f).c_str());
            m.Info(L("ABS v / h", "ABS f / r"), F("%s / %s", i.absF ? L("an", "on") : L("aus", "off"), i.absR ? L("an", "on") : L("aus", "off")).c_str());
        }
    }
}

void TuningPage(Menu& m) {
    m.Title(L("PHYSIK & TUNING", "PHYSICS & TUNING"));
    uintptr_t car = game::PlayerCar();
    PhysNoCar(m, car);
    static int preset = 0;
    static const char* presets[phys::PRESET_COUNT];
    for (int p = 0; p < phys::PRESET_COUNT; ++p) presets[p] = phys::PresetName(p, S.lang == 1);
    if (m.List(L("Vorlage", "Preset"), preset, presets, phys::PRESET_COUNT,
               L("Setzt alle Physik-Regler auf eine Mischung. Standard = genau das geladene Auto. Danach frei weiter anpassbar.",
                 "Sets every physics control to a mix. Standard = exactly the loaded car. Fine-tune freely afterwards."))) {
        phys::ApplyPreset(preset);
        g_tune.governorOff = preset == phys::PRESET_EXTREME || preset == phys::PRESET_CHAOS || preset == phys::PRESET_DRIFT;
        g_tune.downforce = preset == phys::PRESET_BALANCED ? 1.05f : preset == phys::PRESET_EXTREME ? 1.45f : preset == phys::PRESET_CHAOS ? 0.0f : 1.0f;
        if (preset == phys::PRESET_STANDARD) g_tune = Tuning();
        m.Notify("%s: %s", L("Vorlage", "Preset"), presets[preset]);
    }
    m.Sub(L("Motor", "Engine"), PhysEnginePage, L("Drehmoment, Antriebskraft, Schwungmasse, Drehzahlgrenze.", "Torque, drive force, flywheel, rev limit."));
    m.Sub(L("Getriebe & Antrieb", "Gearbox & Drive"), PhysGearboxPage, L("Sofort schalten, Heck/Front/Allrad.", "Instant shifting, RWD/FWD/AWD."));
    m.Sub(L("Reifen & Haftung", "Tyres & Grip"), PhysTyrePage, L("Reifentyp und Haftung je Achse, auch die Regenreifen des Spiels.", "Tyre type and grip per axle, including the game's rain tyres."));
    m.Sub(L("Lenkung & Fahrwerk", "Steering & Chassis"), PhysChassisPage, L("Lenkung, Gierträgheit, Stabilisatoren, Federn, Dämpfer, Schwerpunkt, Fix für den AntiDive-Fehler.", "Steering, yaw inertia, anti-roll bars, springs, dampers, centre of gravity, fix for the AntiDive bug."));
    m.Sub(L("Bremsen", "Brakes"), PhysBrakePage, L("Bremskraft, ABS, Handbremse.", "Brake force, ABS, handbrake."));

    m.Section(L("KAROSSERIE & LUFT", "BODY & AIR"));
    m.Float(L("Gewicht", "Mass"), g_tune.mass, 0.3f, 3.0f, 0.05f, "x%.2f",
            L("Faktor auf Mass aus car.ini (nur der Fahrzeugteil der Physik, der Kollisionskörper behält sein Gewicht).",
              "Multiplier on Mass from car.ini (the car-dynamics side only; the collision body keeps its weight)."));
    m.Float(L("Anpressdruck", "Downforce"), g_tune.downforce, 0.0f, 5.0f, 0.1f, "x%.1f",
            L("Faktor auf AeroFront/RearDownforceCoefficient. Mehr = mehr Grip bei Tempo.", "Multiplier on the aero downforce coefficients. More = more grip at speed."));
    m.Toggle(L("Kein Luftwiderstand", "No air drag"), phys::cfg.noDrag,
             L("AeroDragCoefficient = 0: das Auto wird oben raus nicht mehr gebremst, nur noch durch Gänge und Drehzahlgrenze.",
               "AeroDragCoefficient = 0: nothing slows the car at the top end except gearing and the rev limit."));
    m.Toggle(L("Tempolimit aus", "Remove speed governor"), g_tune.governorOff, L("Setzt SpeedGovernor auf 0 (Begrenzer aus).", "Sets SpeedGovernor to 0 (limiter off)."));
    m.Toggle(L("Geist (keine Autokollision)", "Ghost (no car collision)"), phys::cfg.ghost,
             L("Du fährst durch Cops, Gegner und Verkehr hindurch. Wände, Leitplanken und Boden bleiben fest. Nutzt die Kollisionspause, die das Spiel selbst nach einem Reset setzt.",
               "You drive straight through cops, rivals and traffic. Walls, barriers and the ground stay solid. Uses the collision pause the game itself sets after a reset."));
    m.Toggle(L("KI-Querschlupf ändern", "Override AI slip correction"), g_tune.rearSlideOn,
             L("Überschreibt RearSlideFactor mit dem Wert darunter.", "Replaces RearSlideFactor with the value below."));
    m.Float(L("KI-Querschlupf", "AI slip correction"), g_tune.rearSlide, 0.0f, 10.0f, 0.1f, "%.1f",
            L("RearSlideFactor: nur für KI-gesteuerte Autos (auch Autopilot) - dämpft deren seitliches Rutschen. Wirkt nicht auf dein Fahren, kein Drift-Regler.",
              "RearSlideFactor: only for AI-driven cars (autopilot too) - damps their sideways sliding. Does nothing for your own driving, not a drift control."));
    if (m.Action(L("Alles zurücksetzen", "Reset all"), L("Alle Regler zurück, das Auto ist danach wieder genau wie geladen.", "Every control back; the car is exactly as loaded again."))) {
        g_tune = Tuning();
        phys::cfg = phys::Cfg();
        preset = 0;
        m.Notify(L("Physik zurückgesetzt", "Physics reset"));
    }
    if (car) {
        m.Section(L("ORIGINALWERTE (CAR.INI)", "ORIGINAL VALUES (CAR.INI)"));
        m.Info(L("Masse", "Mass"), F("%.0f kg", g_orig.mass).c_str());
        m.Info(L("Abtrieb vorne / hinten", "Downforce front / rear"), F("%.3f / %.3f", g_orig.frontDF, g_orig.rearDF).c_str());
        m.Info("RearSlideFactor", F("%.3f", g_orig.rearSlide).c_str());
        m.Info("SpeedGovernor", g_orig.governor > 0 ? F("%.0f %s", ToUnit(g_orig.governor), Unit()).c_str() : L("aus", "off"));
    }
}

const char* PhaseName(int p) {
    switch (p) {
    case 1: return L("Start", "starting");
    case 2: return L("aktiv", "active");
    case 3: return L("verhaftet", "busted");
    case 4: return L("Bust-Sequenz", "bust sequence");
    default: return L("keine", "none");
    }
}

// ---- "everything at once": pursuit at level 5, two backups, roadblock, helicopter - one after another, as the game
// only accepts each request once the one before it is running
int g_allOutStep = -1;
double g_allOutT = 0.0, g_allOutDeadline = 0.0;
int g_allOutOk = 0;

void AllOutFrame() {
    if (g_allOutStep < 0) return;
    if (!game::PlayerCar()) {
        g_allOutStep = -1;
        return;
    }
    double now = util::Seconds();
    if (now < g_allOutT) return;
    g_allOutT = now + 0.7;
    int pc = game::PlayerChase();
    switch (g_allOutStep) {
    case 0:
        g_allOutOk = 0, g_allOutDeadline = now + 10.0;
        if (pc < 0) {
            uintptr_t copCar = 0;
            game::CopResult r = game::StartPursuit(copCar);
            if (r == game::COP_OK && copCar) PlaceRelative(copCar, game::PlayerCar(), -45.0f, 0.0f), ++g_allOutOk;
            util::Log("Alles auf Anschlag: Verfolgung %d", (int)r);
        }
        g_allOutStep = 1;
        break;
    case 1:  // wait until the chase really runs (phase 2): while it is starting the game turns every request down
        if (pc >= 0 && util::ReadOr<int>(game::GetChase(pc).addr + game::CH_PHASE, 0) == 2) {
            util::Write<int>(game::GetChase(pc).addr + game::CH_LEVEL, 5);
            g_allOutStep = 2, g_allOutDeadline = now + 10.0;
        } else if (now > g_allOutDeadline) {
            util::Log("Alles auf Anschlag: keine laufende Verfolgung zustande gekommen");
            g_allOutStep = -1;
        }
        break;
    default: {
        game::CopResult r;
        const char* what;
        if (g_allOutStep <= 3) r = game::CallBackup(), what = "Verstärkung";
        else if (g_allOutStep == 4) r = game::DeployRoadblock(2), what = "Sperre";
        else r = game::RequestHeli(), what = "Hubschrauber";
        if (r == game::COP_STARTING && now < g_allOutDeadline) break;  // the game is still busy: same step again in 0.7 s
        if (r == game::COP_OK) ++g_allOutOk;
        util::Log("Alles auf Anschlag: %s %d", what, (int)r);
        g_allOutDeadline = now + 10.0;
        if (++g_allOutStep > 5) {
            util::Log("Alles auf Anschlag: fertig (%d Einsätze)", g_allOutOk);
            g_allOutStep = -1;
        }
        break;
    }
    }
}

const char* CopText(game::CopResult r) {
    switch (r) {
    case game::COP_OK: return L("Erledigt", "Done");
    case game::COP_NORACE: return L("Kein Rennen", "No race");
    case game::COP_NOCHASE: return L("Keine Verfolgung auf dich (oder keine Cops in diesem Modus)", "No pursuit on you (or no cops in this mode)");
    case game::COP_STARTING: return L("Verfolgung startet gerade - gleich nochmal", "Pursuit is starting - try again in a moment");
    case game::COP_FULL: return L("Schon 3 Cops in der Verfolgung - mehr geht nicht", "Already 3 cops in the pursuit - that is the limit");
    case game::COP_NOCOP: return L("Kein freier Cop mehr", "No free cop left");
    case game::COP_EXISTS: return L("Vor dir steht schon eine Sperre", "There is a roadblock ahead already");
    case game::COP_RESERVED: return L("Die andere Verfolgung belegt das gerade", "The other pursuit holds that right now");
    case game::COP_NOHELI: return L("Kein Hubschrauber frei (oder keiner auf dieser Strecke)", "No helicopter free (or none on this track)");
    case game::COP_HAVEHELI: return L("Der Hubschrauber ist schon da", "The helicopter is here already");
    case game::COP_ALREADY: return L("Du wirst schon verfolgt", "You are being chased already");
    default: return L("Hat nicht geklappt (siehe Log)", "Did not work (see log)");
    }
}

void CopsPage(Menu& m) {
    m.Title(L("POLIZEI & VERFOLGUNG", "POLICE & PURSUIT"));
    bool any = false;
    for (int i = 0; i < 2; ++i) {
        game::Chase c = game::GetChase(i);
        if (c.phase <= 0 || c.phase > 4) continue;
        any = true;
        std::string who = L("?", "?");
        for (int k = 0; k < game::kMaxCars; ++k) {
            uintptr_t car = game::CarAt(k);
            if (car && c.target && util::Ptr(car + game::CAR_RACER) == c.target)
                who = k == game::PlayerIndex() ? L("dich", "you") : CarLabel(k);
        }
        m.Info(F(L("Verfolgung auf %s", "Pursuit on %s"), who.c_str()).c_str(),
               F(L("%s · Stufe %d · %.0f s", "%s · level %d · %.0f s"), PhaseName(c.phase), c.level, c.remain / 60.0f).c_str(),
               L("Phase, Pursuit-Level (1-5) und Rest-Countdown bis zum Entkommen. Unter 20 % hält der Countdown an, solange ein Cop dich bedroht.",
                 "Phase, pursuit level (1-5) and remaining escape countdown. Below 20 % the countdown holds while a cop threatens you."));
    }
    if (!any) m.Info(L("Verfolgung", "Pursuit"), L("keine aktiv", "none active"));
    {
        static const char* const kDe[] = {"wie im Spiel", "Probefahrt", "auch Einzelrennen"};
        static const char* const kEn[] = {"as in the game", "Free Run", "single races too"};
        if (m.List(L("Cops in anderen Modi", "Cops in other modes"), S.copsMode, S.lang == 1 ? kDe : kEn, 3,
                   L("Das Spiel stellt dann beim Rennstart seine normale Polizei bereit: 6 Streifen und 2 Wagen für Sperren, mit Radar, Verfolgungen und Funk. Gilt ab dem nächsten Rennstart. In Einzelrennen fahren dafür höchstens 5 Gegner mit, wie in jedem Rennen mit Polizei.",
                     "The game then sets up its normal police at race start: 6 patrol cars and 2 for roadblocks, with radar, pursuits and radio. Applies from the next race start. Single races then have at most 5 opponents, like every race with police.")))
            SaveSettings();
        if (m.Toggle(L("Große Polizei (12 Wagen)", "Large force (12 cars)"), S.copsBig,
                     L("Statt höchstens 8 stellt das Spiel 12 Polizeiwagen bereit: 8 Streifen und 4 für Sperren, mehr kann seine Einsatzleitung nicht verwalten. Gilt in der Probefahrt und in Einzelrennen mit Polizei ab dem nächsten Rennstart. Neu und noch nicht erprobt.",
                       "The game then provides 12 police cars instead of 8 at most: 8 patrol cars and 4 for roadblocks, the most its dispatcher can handle. Applies in Free Run and in single races with police from the next race start. New and not tried out yet.")))
            SaveSettings();
    }
    m.Section(L("EINSATZ", "DISPATCH"));
    if (m.Action(L("Alles auf Anschlag", "Everything at once"),
                 L("Verfolgung (falls noch keine läuft) auf Stufe 5, zwei Mal Verstärkung, Sperre mit 2 Wagen + Nagelband und der Hubschrauber - nacheinander in gut 4 Sekunden, weil das Spiel jede Anforderung erst annimmt, wenn die vorige läuft. Was nicht mehr frei ist, fällt weg.",
                   "A pursuit (if none is running) at level 5, backup twice, a roadblock with 2 cars + spike strip and the helicopter - one after another within about 4 seconds, because the game only accepts each request once the one before is running. Whatever is no longer free is skipped."),
                 g_allOutStep >= 0 ? L("läuft...", "running...") : nullptr)) {
        if (g_allOutStep < 0) g_allOutStep = 0, g_allOutT = 0.0;
        m.Notify(L("Alles auf Anschlag!", "Everything at once!"));
    }
    game::CopPool pool = game::GetCopPool();
    const char* poolDesc = L("Frei / vorhanden. Das Spiel erzeugt alle Polizeifahrzeuge beim Rennstart: höchstens 8, und mit dir und den Gegnern zusammen höchstens 12. Zwei davon sind Sperr-Cops. Allein sind es also 6 + 2, mit fünf Gegnern 4 + 2. Stehen hier Nullen, schalte eine Seite höher „Cops in anderen Modi“ ein und starte neu. Sperr-Cops fahren nach ihrer Sperre meist in der Verfolgung mit.",
                             "Free / total. The game creates every police unit at race start: 8 at most, and 12 at most together with you and the opponents. Two of them are roadblock cops. So it is 6 + 2 when you are alone and 4 + 2 with five opponents. If these are zero, switch on \"Cops in other modes\" one page up and start again. Roadblock cops usually join the pursuit after their roadblock.");
    m.Info(L("Freie Cops", "Free cops"), F("%d / %d", pool.copsFree, pool.cops).c_str(), poolDesc);
    m.Info(L("Freie Sperr-Cops", "Free roadblock cops"), F("%d / %d", pool.rbCopsFree, pool.rbCops).c_str(), poolDesc);
    m.Info(L("Freie Hubschrauber", "Free helicopters"), F("%d / %d", pool.helisFree, pool.helis).c_str(), poolDesc);
    if (m.Action(L("Verfolgung starten", "Start a pursuit"),
                 L("Der nächste freie Cop nimmt die Verfolgung auf und wird 45 m hinter dich gesetzt.",
                   "The nearest free cop starts a pursuit and is put 45 m behind you."))) {
        uintptr_t copCar = 0;
        game::CopResult r = game::StartPursuit(copCar);
        if (r == game::COP_OK && copCar) PlaceRelative(copCar, game::PlayerCar(), -45.0f, 0.0f);
        m.Notify(CopText(r));
    }
    if (m.Action(L("Verstärkung rufen", "Call backup"),
                 L("Ein weiterer Cop steigt ein - wie die Verstärkung des Spiels kommt er etwa 200 m von hinten. Höchstens 3 Cops pro Verfolgung.",
                   "One more cop joins - like the game's own backup he arrives about 200 m behind you. At most 3 cops per pursuit.")))
        m.Notify(CopText(game::CallBackup()));
    const char* forms[] = {L("1 Wagen + Nagelband", "1 car + spike strip"), L("2 Wagen", "2 cars"), L("2 Wagen + Nagelband", "2 cars + spike strip")};
    m.List(L("Sperre", "Roadblock"), g_rbFormation, forms, 3);
    if (m.Action(L("Straßensperre vor mir", "Roadblock ahead"),
                 L("Die Polizei baut eine Sperre an einem der vorbereiteten Sperrpunkte vor dir auf. Eine Sperre pro Verfolgung - hinter dir wird die alte automatisch abgebaut.",
                   "The police set up a roadblock at one of the prepared spots ahead of you. One per pursuit - once you are past it the old one is removed automatically.")))
        m.Notify(CopText(game::DeployRoadblock(g_rbFormation)));
    int pc = game::PlayerChase();
    if (pc >= 0 && util::ReadOr<int>(game::GetChase(pc).addr + game::CH_RBLOC, -1) >= 0 &&
        m.Action(L("Sperre abbauen", "Remove roadblock"), L("Wie beim Ende einer Verfolgung: Cops und Nagelband werden freigegeben.", "As at the end of a pursuit: cops and spike strip are released.")))
        m.Notify(CopText(game::ClearRoadblock()));
    if (game::HeliSummoned()) {
        if (m.Action(L("Hubschrauber wegschicken", "Send the helicopter away"), L("Er bricht ab und fliegt davon.", "It breaks off and flies away."))) {
            game::SendHeliHome();
            m.Notify(L("Hubschrauber fliegt ab", "Helicopter leaves"));
        }
    } else if (m.Action(L("Hubschrauber rufen", "Call the helicopter"),
                        L("Startet sofort, statt nach der üblichen Wartezeit. Geht auch ohne Verfolgung und ohne Cops, zum Beispiel in der Probefahrt: Dann bleibt er bei dir, bis du ihn wegschickst.",
                          "Takes off at once instead of after the usual delay. Also works without a pursuit and without cops, for example in Free Run: then it stays with you until you send it away."))) {
        game::CopResult r = game::RequestHeli();
        if (r == game::COP_NOCHASE) r = game::SummonHeli();
        m.Notify(CopText(r));
    }
    bool forceRb = g_forceRoadblock.value != 0;
    if (m.Toggle(L("Polizei plant Sperren", "Police plan roadblocks"), forceRb,
                 L("Der versteckte Schalter forceRoadblockStrategy: Ab Stufe 3 wählt die Polizei immer die Sperr-Taktik, sofern genug Sperr-Cops und ein Nagelband frei sind.",
                   "The hidden switch forceRoadblockStrategy: from level 3 the police always pick the roadblock tactic if enough roadblock cops and a spike strip are free.")))
        g_forceRoadblock.value = forceRb ? 1 : 0;
    m.Int(L("Startstufe neuer Verfolgungen", "Level of new pursuits"), g_startLevelSel, 0, 5, 1, g_startLevelSel ? L("Stufe %d", "level %d") : L("normal", "normal"),
          L("Der versteckte Wert startPursuitLevel: Jede neue Verfolgung beginnt auf dieser Stufe (1-5).", "The hidden value startPursuitLevel: every new pursuit starts at this level (1-5)."));

    m.Section(L("NAGELBÄNDER & HUBSCHRAUBER", "SPIKE STRIPS & HELICOPTER"));
    {
        static const char* const kDe[] = {"Fässer (normal)", "Fässer + Bänder", "nur Bänder", "nichts"};
        static const char* const kEn[] = {"barrels (normal)", "barrels + strips", "strips only", "nothing"};
        if (m.List(L("Hubschrauber wirft", "Helicopter drops"), spikes::heliDrops, S.lang == 1 ? kDe : kEn, 4,
                   L("Auf der PlayStation 2 legt er dir Nagelbänder vor das Auto, am PC wirft er Fässer. Es fällt aus dem Hubschrauber und liegt so weit vorn, dass dir etwa sechs Sekunden zum Ausweichen bleiben.",
                     "On the PlayStation 2 it puts spike strips in front of your car, on the PC it drops barrels. It falls out of the helicopter and lands so far ahead that you have about six seconds to steer around it.")))
            SaveSettings();
        auto say = [&](spikes::Result r) {
            m.Notify(r == spikes::OK        ? L("Nagelband liegt", "Spike strip is down")
                     : r == spikes::NOFREE  ? L("Kein Nagelband frei (Straßensperre)", "No spike strip free (roadblock)")
                     : r == spikes::NOROAD  ? L("Dort ist keine Straße", "No road there")
                     : r == spikes::NORACE  ? L("Kein Rennen aktiv", "No race running")
                                            : L("Ging nicht", "Failed"));
        };
        if (m.Action(L("Nagelband hinter mir ablegen", "Drop a spike strip behind me"),
                     L("Quer über die Straße, direkt hinter deinem Auto. Gegner und auch Cops fahren sich daran die Reifen platt. Das Spiel hat zwei Bänder, Straßensperren brauchen dieselben. Liegen beide, wandert das ältere mit.",
                       "Across the road, right behind your car. Opponents and cops too get flat tyres from it. The game has two strips and roadblocks need the same ones. If both are out, the older one is moved.")))
            say(spikes::Behind(game::PlayerCar()));
        if (m.Action(L("Nagelband vor mich legen", "Put a spike strip ahead of me"),
                     L("Auf der Straße vor dir, je nach Tempo 50 bis 180 m entfernt. Trifft auch dich, außer „Nagelbänder wirkungslos“ ist an.",
                       "On the road ahead, 50 to 180 m away depending on your speed. It gets you too, unless \"Spike strips harmless\" is on.")))
            say(spikes::Ahead(game::PlayerCar()));
        int laid = spikes::Laid(), freeStrips = spikes::Free();
        if (m.Action(L("Meine Nagelbänder wegräumen", "Clear my spike strips"), L("Sonst verschwinden sie nach 90 Sekunden oder wenn du 400 m weg bist.", "Otherwise they go after 90 seconds or once you are 400 m away."),
                     freeStrips < 0 ? "-" : F(L("%d liegen, %d frei", "%d out, %d free"), laid, freeStrips).c_str()))
            spikes::Clear();
    }

    m.Section(L("SCHROTTBARE COPS", "WRECKABLE COPS"));
    if (m.Toggle(L("Cops sind schrottbar", "Cops can be wrecked"), copwreck::on,
                 L("Wie auf der PlayStation 2: Harte Treffer gegen Autos und Wände setzen einem Cop zu, bis er mit qualmendem Motor liegen bleibt. Ist der letzte raus, endet die Verfolgung sofort. Das Spiel räumt das Wrack weg, sobald du weit genug weg bist.",
                   "Like on the PlayStation 2: hard hits against cars and walls wear a cop down until he stops with a smoking engine. Once the last one is out, the pursuit ends at once. The game clears the wreck away when you are far enough off.")))
        SaveSettings();
    if (copwreck::on) {
        static const char* const kDe[] = {"wenig", "normal", "viel"};
        static const char* const kEn[] = {"little", "normal", "a lot"};
        if (m.List(L("  Halten aus", "  They can take"), copwreck::tough, S.lang == 1 ? kDe : kEn, 3,
                   L("Zählt, wie viel Tempo ein Aufprall den Cop kostet: Normal reichen 80 km/h auf einmal (wenig: 50, viel: 115), Rempler tun kaum etwas. Kracht er in andere Autos oder die eigene Straßensperre, zählt das fast voll. Ohne dein Zutun an Wand oder Schild geht keiner ganz kaputt.",
                     "What counts is how much speed an impact costs the cop: normally 80 km/h at once will do (little: 50, a lot: 115), nudges hardly matter. Crashing into other cars or his own roadblock counts almost in full. Without your doing no wall or sign finishes him off.")))
            SaveSettings();
        if (m.Toggle(L("  Funk dazu", "  Radio lines"), copwreck::radio,
                     L("Passende Sprüche aus den Aufnahmen des Spiels, zum Beispiel „He's wrecked!“ von einem Kollegen.",
                       "Fitting lines from the game's own recordings, for example \"He's wrecked!\" from a colleague.")))
            SaveSettings();
        std::string cond;
        int chaseNow = game::PlayerChase();
        for (int i = 0; chaseNow >= 0 && i < 3 && i < util::ReadOr<int>(game::GetChase(chaseNow).addr + game::CH_COPCOUNT, 0); ++i) {
            uintptr_t cop = util::Ptr(game::GetChase(chaseNow).addr + game::CH_COPS + i * 4);
            int d = cop ? copwreck::Damage(util::Ptr(cop + game::ENT_CAR)) : -1;
            if (d >= 0) cond += F(cond.empty() ? "%d %%" : " · %d %%", 100 - d);
        }
        m.Info(L("  Zustand deiner Verfolger", "  Shape of your pursuers"), cond.empty() ? "-" : cond.c_str(),
               L("Was die Cops in deiner Verfolgung noch aushalten. Bei 0 % bleibt einer liegen.", "What the cops in your pursuit can still take. At 0 % one stops for good."));
        m.Info(L("  Geschrottet in diesem Rennen", "  Wrecked in this race"), F("%d", copwreck::Wrecked()).c_str());
    }

    m.Section(L("SCHUTZ", "PROTECTION"));
    m.Toggle(L("Cops einfrieren", "Freeze cops"), g_freezeCopsOn,
             L("Der versteckte Schalter freezeCops: Cops erkennen dich nicht mehr und bleiben passiv. Das Spiel hält damit auch die Gegner an - das Menü patcht diese Abfrage für Gegner weg, sie fahren weiter.",
               "The hidden switch freezeCops: cops no longer detect you and stay passive. The game also stops racers with it - the menu patches that check out for racers, they keep driving."));
    {
        static const char* const kBustDe[] = {"normal", "Balken ohne Festnahme", "unmöglich"};
        static const char* const kBustEn[] = {"normal", "bar but no bust", "impossible"};
        m.List(L("Festnahme", "Busts"), g_bustMode, S.lang == 1 ? kBustDe : kBustEn, 3,
               L("Normal: Cops können dich verhaften. Balken ohne Festnahme: der Busted-Balken läuft voll, die Festnahme bleibt aber aus und die Verfolgung geht weiter - gut für Filmszenen. Unmöglich: Festnahme-Radius 0, der Balken startet gar nicht.",
                 "Normal: cops can bust you. Bar but no bust: the busted bar fills up but the arrest never happens and the pursuit goes on - nice for film shots. Impossible: bust radius 0, the bar never starts."));
    }
    m.Toggle(L("Radar ignoriert dich", "Radar ignores you"), g_radarRev.active,
             L("Die Radarfalle löst nicht mehr wegen Tempo aus (Grenzen 60 / -15 mph ausgehebelt).", "Speed traps no longer trigger on speed (60 / -15 mph limits disabled)."));
    g_radarFwd.active = g_radarRev.active;
    m.Toggle(L("Nagelbänder wirkungslos", "Spike strips harmless"), g_noSpikes,
             L("Patcht den Reifentest für dein Auto weg. Schon platte Reifen repariert 'Reparieren' unter Fahrzeug.",
               "Patches out the tyre check for your car. Tyres that are already flat: use 'Repair' under Vehicle."));

    m.Section(L("VERFOLGUNG", "PURSUIT"));
    m.Toggle(L("Countdown hält nie an", "Countdown never holds"), g_noHold,
             L("Normal friert der Entkommen-Countdown unter 20 % ein, wenn ein Cop dich bedroht. Hiermit läuft er immer weiter.",
               "Normally the escape countdown freezes below 20 % while a cop threatens you. With this it always keeps running."));
    m.Toggle(L("Verfolgung endlos", "Endless pursuit"), g_endlessChase,
             L("Hält den Countdown voll - du kannst nicht mehr entkommen.", "Keeps the countdown full - you can no longer escape."));
    m.Int(L("Pursuit-Level fixieren", "Lock pursuit level"), g_levelLock, 0, 5, 1, g_levelLock ? L("Stufe %d", "level %d") : L("aus", "off"),
          L("Zwingt laufende Verfolgungen auf eine Stufe (1-5). Höhere Stufe = mehr Verstärkung, Sperren, Nagelbänder.",
            "Forces running pursuits to a level (1-5). Higher level = more backup, roadblocks, spike strips."));
    m.Toggle(L("Cops gewinnen immer", "Cops always win"), g_copsWin.active, L("Wie der Schalter -aicopswin: Entkommen wird zur Festnahme.", "Like the -aicopswin switch: an escape becomes a bust."));
    if (m.Action(L("Sofort entkommen", "Escape now"), L("Setzt in jeder aktiven Verfolgung die Ergebnis-Anforderung auf 'entkommen'.", "Requests the result 'escaped' in every active pursuit."))) {
        RequestChaseResult(2);
        m.Notify(L("Entkommen angefordert", "Escape requested"));
    }
    if (m.Action(L("Sofort verhaften lassen", "Get busted now"), L("Beendet aktive Verfolgungen mit einer Festnahme.", "Ends active pursuits with a bust."))) {
        RequestChaseResult(1);
        m.Notify(L("Festnahme angefordert", "Bust requested"));
    }
    m.EndSection();
    m.Sub(L("Cop-Parameter", "Cop parameters"), CopParamsPage,
          L("Die Cop.*-Werte aus AI/racetune.ini live (bis zum nächsten Rennstart) und die Verfolgungswerte (wartende Radar-Cops, Verstärkung, Hubschrauber, Fluchtzeiten, Schonfrist, Radar), die gesetzt bleiben.",
            "The Cop.* values from AI/racetune.ini live (until the next race start) and the pursuit values (waiting radar cops, backup, helicopter, escape times, grace period, radar) that stay set."));
}

void LiveFloat(Menu& m, const char* label, int off, float mn, float mx, float step, const char* fmt, const char* desc) {
    uintptr_t ai = game::AISystem();
    if (!ai) {
        m.Info(label, "-", desc);
        return;
    }
    float v = util::ReadOr<float>(ai + off, 0.0f);
    if (m.Float(label, v, mn, mx, step, fmt, desc)) util::Write<float>(ai + off, v);
}

void CopParamsPage(Menu& m) {
    m.Title(L("COP-PARAMETER", "COP PARAMETERS"));
    if (!game::AISystem()) m.Info("Status", L("AI-System nicht geladen", "AI system not loaded"));
    LiveFloat(m, L("Bedrohungsradius", "Threat radius"), game::AI_THREAT_RADIUS, 0.0f, 300.0f, 5.0f, "%.0f m",
              L("Cop.Threat.radius: in diesem Abstand zählt ein Cop als Bedrohung (hält den Countdown an).", "Cop.Threat.radius: within this distance a cop counts as a threat (holds the countdown)."));
    LiveFloat(m, L("Verhaftungsradius", "Bust radius"), game::AI_BUST_RADIUS, 0.0f, 100.0f, 1.0f, "%.0f m",
              L("Cop.Bust.radius: so nah muss ein Cop für eine Festnahme sein.", "Cop.Bust.radius: how close a cop must be to bust you."));
    LiveFloat(m, L("Verhaftungs-Tempo", "Bust speed"), game::AI_BUST_SPEED, 0.0f, 100.0f, 1.0f, "%.0f",
              L("Cop.Bust.speed: unter diesem Tempo kann man verhaftet werden.", "Cop.Bust.speed: below this speed you can be busted."));
    LiveFloat(m, L("Verhaftungszeit", "Bust time"), game::AI_BUST_TIME, 0.0f, 30.0f, 0.5f, "%.1f s",
              L("Cop.Bust.time: so lange müssen Radius und Tempo erfüllt sein.", "Cop.Bust.time: how long radius and speed must hold."));
    LiveFloat(m, L("Radar-Vorlauf", "Radar lead time"), game::AI_RADAR_TIME, 0.0f, 10.0f, 0.1f, "%.1f s",
              L("Cop.Radar.time: Radarreichweite = max(40 m, Tempo × Zeit).", "Cop.Radar.time: radar range = max(40 m, speed × time)."));
    m.Section(L("Verfolgung (bleibt gesetzt)", "Pursuit (stays set)"),
              L("Werte aus AIChaseDefs.ini und racetune.ini. Was du hier änderst, setzt das Menü jeden Tick wieder - es gilt also auch in den nächsten Rennen und wird in der INI gespeichert. Markierte Werte (*) sind von dir gesetzt.",
                "Values from AIChaseDefs.ini and racetune.ini. What you change here the menu writes again every tick, so it also holds in the next races and is saved in the INI. Marked values (*) are set by you."));
    bool any = false;
    for (ChaseVal& c : g_chaseVals) {
        float raw;
        bool live = ChaseReadRaw(c, raw);
        float shown = c.set ? c.val : (live ? raw / c.scale : 0.0f);
        char label[96];
        sprintf_s(label, "%s%s", L(c.de, c.en), c.set ? " *" : "");
        if (!live && !c.set) {
            m.Info(label, "-", L(c.dde, c.den));
            continue;
        }
        if (c.addr == game::kRadarFwdMph && g_radarRev.active) {
            m.Info(label, L("aus (Radar ignoriert dich)", "off (radar ignores you)"), L(c.dde, c.den));
            continue;
        }
        if (m.Float(label, shown, c.mn, c.mx, c.step, c.fmt, L(c.dde, c.den))) {
            if (!c.haveOrig && live) c.orig = raw, c.haveOrig = true;
            c.val = shown;
            c.set = true;
        }
        any = any || c.set;
    }
    if (any && m.Action(L("Verfolgungswerte zurücksetzen", "Reset pursuit values"),
                        L("Gibt alle Werte dieses Abschnitts ans Spiel zurück (beim nächsten Rennstart lädt es wieder seine INI-Werte).",
                          "Hands every value of this section back to the game (at the next race start it loads its INI values again)."))) {
        for (ChaseVal& c : g_chaseVals) {
            if (c.set && c.haveOrig && !(c.addr == game::kRadarFwdMph && g_radarRev.active)) ChaseWriteRaw(c, c.orig);
            c.set = false;
            c.haveOrig = false;
        }
        m.Notify(L("Verfolgungswerte zurückgesetzt", "Pursuit values reset"));
    }
    m.EndSection();
}

void ChaseLoad() {
    for (ChaseVal& c : g_chaseVals) {
        char b[32];
        GetPrivateProfileStringA("Police", c.key, "", b, sizeof(b), g_ini);
        if (!b[0]) continue;
        float v = (float)atof(b);
        if (v < c.mn) v = c.mn;
        if (v > c.mx) v = c.mx;
        c.val = v;
        c.set = true;
    }
}

void ChaseSave() {
    for (const ChaseVal& c : g_chaseVals) {
        if (!c.set) {
            WritePrivateProfileStringA("Police", c.key, nullptr, g_ini);
            continue;
        }
        char b[32];
        sprintf_s(b, "%g", c.val);
        WritePrivateProfileStringA("Police", c.key, b, g_ini);
    }
}

const char* RaceTypeName(int t) {
    switch (t) {
        case 0: return L("Einzelrennen", "Single race");
        case 1: return "Knockout";
        case 2: return L("Turnier", "Tournament");
        case 3: return L("Zeitfahren", "Time trial");
        case 4: return L("Radarfalle", "Speed trap");
        case 5: return L("Probefahrt", "Free Run");
        case 6: return L("Cop gegen Raser", "Cop vs. racer");
        case 8: return L("Rennen", "Race");
        case 9: return L("Erste Festnahme", "First bust");
        case 10: return L("Quoten-Challenge", "Quota challenge");
        case 7: case 11: case 12: case 13: return L("Zeit-Event", "Timed event");
        default: return "?";
    }
}

std::string RacePhaseText(const game::RaceState& st) {
    if (st.finalized) return L("Ergebnis", "Results");
    if (st.endTick >= 0) return L("Rennende läuft", "Race ending");
    if (!st.started) {
        if (st.startTick == 0) return L("Startaufstellung", "Starting grid");
        int left = st.startTick - st.simTick;
        return F(L("Countdown (%.1f s)", "Countdown (%.1f s)"), left > 0 ? left / 60.0f : 0.0f);
    }
    return L("läuft", "running");
}

const char* RaceCmdText(int r) {
    return r == 0 ? L("OK", "OK") : r == 1 ? L("Gerade nicht möglich (Pause, Dialog oder Festnahme läuft)", "Not possible right now (pause, dialog or bust running)")
                                           : L("Kein Offline-Rennen", "No offline race");
}

// countdown, restart/quit, laps, clock, difficulty, lose - RE-5
void RaceFlowItems(Menu& m) {
    game::RaceState st = game::GetRaceState();
    if (!st.ok) return;
    if (!st.started) {
        if (m.Action(L("Countdown überspringen", "Skip countdown"), L("Startet das Rennen sofort.", "Starts the race right now.")))
            m.Notify(game::SkipCountdown() == 0 ? L("Los!", "Go!") : L("Countdown läuft noch nicht", "Countdown not running yet"));
    }
    m.Toggle(L("Countdown immer überspringen", "Always skip countdown"), g_skipCountdown,
             L("Jedes Rennen startet ohne die 5 Sekunden Countdown. Die KI ist dabei vielleicht einen Moment langsamer am Start.",
               "Every race starts without the 5 second countdown. The AI may be a moment slower off the line."));
    if (m.Action(L("Neu starten", "Restart"), L("Wie Neustart im Pausemenü, nur ohne Rückfrage.", "Like restart in the pause menu, without the question.")))
        m.Notify("%s", game::RequestRaceCommand(game::RACECMD_RESTART) == 0 ? L("Neustart...", "Restarting...") : RaceCmdText(1));
    if (m.Action(L("Rennen verlassen", "Quit race"), L("Wie Beenden im Pausemenü, ohne Rückfrage - zurück ins Hauptmenü.", "Like quit in the pause menu, without the question - back to the main menu.")))
        m.Notify("%s", game::RequestRaceCommand(game::RACECMD_QUIT) == 0 ? L("Verlasse das Rennen...", "Leaving the race...") : RaceCmdText(1));
    if (st.started && !st.finalized && st.endTick < 0) {
        int secs = st.clock / 60;
        if (m.Int(L("Rennzeit", "Race time"), secs, 0, 5999, 5, "%d s",
                  L("Setzt die Rennuhr. Nicht unter eine schon gefahrene Rundenzeit, sonst gäbe es negative Runden.",
                    "Sets the race clock. Not below a lap time already set, that would make negative laps."))) {
            int r = game::SetRaceClock(secs * 60);
            if (r == 0) g_lastRaceClock = secs * 60;  // our own jump back is not a restart
            if (r == 0 && g_freezeRaceClock) g_frozenRaceClock = secs * 60;
            if (r == 1) m.Notify(L("Nicht unter die letzte Rundenzeit (%d s)", "Not below the last lap time (%d s)"), game::LatestLapTicks() / 60);
        }
    }
    if (game::IsRaceTrackLoop() && (st.vt == game::kRaceVtSingle || st.vt == game::kRaceVtGeneric)) {
        int laps = st.laps;
        if (m.Int(L("Runden (live)", "Laps (live)"), laps, 1, 20, 1, "%d",
                  L("Ändert die Rundenzahl mitten im Rennen. Nur Einzelrennen auf Rundkursen, und nicht unter eine Runde, die schon jemand beendet hat.",
                    "Changes the lap count mid-race. Single races on circuits only, and not below a lap someone already finished."))) {
            int r = game::SetRaceLaps(laps);
            if (r == 2) m.Notify(L("Jemand hat diese Runde schon beendet", "Someone already finished that lap"));
            else if (r != 0) m.Notify(L("Geht hier nicht", "Not possible here"));
        }
    }
    static const char* kDiffDe[] = {"Anfänger", "Fortgeschritten", "Profi"};
    static const char* kDiffEn[] = {"Beginner", "Intermediate", "Advanced"};
    int d = st.difficulty < 0 || st.difficulty > 2 ? 0 : st.difficulty;
    if (m.List(L("Schwierigkeit (live)", "Difficulty (live)"), d, S.lang == 1 ? kDiffDe : kDiffEn, 3,
               L("Die KI-Entscheidungen und neue Verfolgungen lesen das live; die Tempowerte der KI erst beim nächsten Rennen.",
                 "AI decisions and new pursuits read it live; the AI speed values only at the next race.")))
        game::SetDifficulty(d);
    if (st.vt == game::kRaceVtSingle && st.started &&
        m.Action(L("Sofort verlieren", "Lose right now"), L("Gibt das Einzelrennen auf - das Spiel wertet es wie eine Festnahme. Zählt in der Statistik!",
                                                             "Gives up the single race - the game counts it like a bust. Counts in your stats!"))) {
        int r = game::LoseRace();
        m.Notify(r == 0 ? L("Verloren...", "Lost...") : r == 1 ? L("Nur im Einzelrennen", "Single race only") : L("Schon raus oder kein Rennen", "Already out or no race"));
    }

    m.Section("FREE ROAM");
    m.Info(L("Modus", "Mode"), F("%s · %s", RaceTypeName(st.type), RacePhaseText(st).c_str()).c_str(),
           L("Für Free Roam im Spiel den Modus Probefahrt (englisch Free Run) wählen: keine Gegner, nur Verkehr.",
             "For free roam pick the game's Free Run mode: no opponents, just traffic."));
    if (m.Toggle(L("Free Roam (keine Runden, kein Ende)", "Free roam (no laps, no end)"), g_freeRoam,
                 L("Schaltet die Rundenwertung ab: keine Ziellinie, kein Rennende, kein Ergebnis - einfach fahren. Geht in jedem Offline-Rennen (Gegner fahren dann auch endlos), gedacht für die Probefahrt. Neues Rennen = wieder aus.",
                   "Turns lap counting off: no finish line, no race end, no results - just drive. Works in any offline race (opponents then race forever too), meant for Free Run. New race = off again.")))
        g_freeRoamRace = g_freeRoam ? st.race : 0;
    m.Toggle(L("Automatisch in der Probefahrt", "Automatic in Free Run"), S.freeRoamAuto,
             L("Schaltet Free Roam in jeder Probefahrt von selbst ein.", "Switches free roam on by itself in every Free Run race."));
}

// ------------------------------------------------------------------------------ chaos mode
// Every N seconds of game time one random effect from the menu's native building blocks runs for a while and is then
// undone (like Chaos Mod in GTA V). Timing uses the sim tick, so pause, menu pause and slow motion stop the clock too.
int g_chaosCur = -1, g_chaosNext = -1, g_chaosEnd = -1, g_chaosLastTick = -1;
uintptr_t g_chaosCar = 0;
bool g_chaosNow = false;                         // menu: trigger the next effect at once

struct ChaosSave {
    float gravity, slowFactor, fieldR, fieldP, orbitR, orbitS, bounceVy;
    bool slowmo, field, orbit, bounce, bounceMe;
    int fieldT, orbitT, bounceT, tilt, tiltWho;
    world::StormCfg storm;
    world::RainCfg rain;
    world::FogCfg fog;
    world::LightCfg light;
    world::VisCfg vis;
    world::FxCfg fx;
    world::SnowCfg snow;
} g_chaosSave;

void ChaosSaveState() {
    ChaosSave& c = g_chaosSave;
    c.gravity = g_gravityMul, c.slowFactor = g_slowmoFactor, c.slowmo = g_slowmo;
    c.field = g_field, c.fieldR = g_fieldRadius, c.fieldP = g_fieldPower, c.fieldT = g_fieldTarget;
    c.orbit = g_orbit, c.orbitR = g_orbitRadius, c.orbitS = g_orbitSpeed, c.orbitT = g_orbitTarget;
    c.bounce = g_bounce, c.bounceVy = g_bounceVy, c.bounceT = g_bounceTarget, c.bounceMe = g_bounceMe;
    c.fog = world::fog, c.light = world::light, c.vis = world::vis, c.fx = world::fx;
    c.storm = world::storm, c.rain = world::rain, c.snow = world::snow, c.tilt = g_tilt, c.tiltWho = g_tiltWho;
}

typedef bool (*ChaosFn)();
struct ChaosFx {
    const char *de, *en;
    bool hitsMe;    // only with "effects on you"
    bool timed;     // runs for the effect duration and is undone afterwards
    ChaosFn start;  // false = not possible right now (another one is drawn)
    void (*stop)();
};

uintptr_t ChaosMe() { return game::PlayerCar(); }

bool ChaosAll(void (*fn)(uintptr_t car)) {
    uintptr_t me = ChaosMe();
    int n = 0;
    for (int i = 0; i < game::kMaxCars; ++i) {
        uintptr_t c = game::CarAt(i);
        if (!c || c == me || !game::CarActive(c) || Distance(c, me) > 250.0f) continue;
        fn(c);
        ++n;
    }
    return n > 0;
}

const ChaosFx kChaos[] = {
    {"Mond-Schwerkraft", "Moon gravity", false, true, [] { g_gravityMul = 0.165f; return true; }, [] { g_gravityMul = g_chaosSave.gravity; }},
    {"Zeitlupe", "Slow motion", false, true, [] { g_slowmo = true, g_slowmoFactor = 0.4f; return true; },
     [] { g_slowmo = g_chaosSave.slowmo, g_slowmoFactor = g_chaosSave.slowFactor; }},
    {"Alles im Zeitraffer", "Fast forward", false, true, [] { g_slowmo = true, g_slowmoFactor = 1.6f; return true; },
     [] { g_slowmo = g_chaosSave.slowmo, g_slowmoFactor = g_chaosSave.slowFactor; }},
    {"Alle fliegen", "Everybody flies", false, false, [] { return ChaosAll([](uintptr_t c) { Launch(c); }); }, nullptr},
    {"Alle bleiben stehen", "Everybody stops", false, false, [] { return ChaosAll([](uintptr_t c) { Stop(c); }); }, nullptr},
    {"Kraftfeld", "Force field", false, true, [] { g_field = true, g_fieldPower = 90.0f, g_fieldRadius = 35.0f, g_fieldTarget = 3; return true; },
     [] { g_field = g_chaosSave.field, g_fieldPower = g_chaosSave.fieldP, g_fieldRadius = g_chaosSave.fieldR, g_fieldTarget = g_chaosSave.fieldT; }},
    {"Magnet", "Magnet", false, true, [] { g_field = true, g_fieldPower = -45.0f, g_fieldRadius = 60.0f, g_fieldTarget = 3; return true; },
     [] { g_field = g_chaosSave.field, g_fieldPower = g_chaosSave.fieldP, g_fieldRadius = g_chaosSave.fieldR, g_fieldTarget = g_chaosSave.fieldT; }},
    {"Orbit", "Orbit", false, true, [] { g_orbit = true, g_orbitRadius = 14.0f, g_orbitSpeed = 1.3f, g_orbitTarget = 3; return true; },
     [] { g_orbit = g_chaosSave.orbit, g_orbitRadius = g_chaosSave.orbitR, g_orbitSpeed = g_chaosSave.orbitS, g_orbitTarget = g_chaosSave.orbitT; }},
    {"Hüpfburg", "Bouncy castle", false, true, [] { g_bounce = true, g_bounceVy = 8.0f, g_bounceTarget = 3, g_bounceMe = g_chaosHitMe; return true; },
     [] { g_bounce = g_chaosSave.bounce, g_bounceVy = g_chaosSave.bounceVy, g_bounceTarget = g_chaosSave.bounceT, g_bounceMe = g_chaosSave.bounceMe; }},
    {"Reifenplatzer", "Flat tyre", true, true,
     [] {
         uintptr_t me = ChaosMe();
         return me && game::FlatTyres(me) == 0 && game::PunctureTyres(me, 1u << (rand() % 4)) > 0;
     },
     [] { if (ChaosMe()) game::RepairTyres(ChaosMe()); }},
    {"Abflug", "Lift-off", true, false, [] { return ChaosMe() && game::AddVelocity(ChaosMe(), 0.0f, 16.0f, 0.0f); }, nullptr},
    {"Unsichtbare Gegner", "Invisible opponents", false, true, [] { world::vis.hideOthers = true; return true; },
     [] { world::vis.hideOthers = g_chaosSave.vis.hideOthers; }},
    {"Nebelsuppe", "Pea soup", false, true, [] { world::ApplyPreset(world::PRESET_FOG); return true; },
     [] { world::fog = g_chaosSave.fog, world::light = g_chaosSave.light, world::vis.headlights = g_chaosSave.vis.headlights; }},
    {"Plötzlich Nacht", "Sudden night", false, true, [] { world::ApplyPreset(world::PRESET_NIGHT); return true; },
     [] { world::fog = g_chaosSave.fog, world::light = g_chaosSave.light, world::vis.headlights = g_chaosSave.vis.headlights; }},
    {"Alle Autos brennen", "Every car on fire", false, true,
     [] {
         world::fx.emitter = 6, world::fx.target = world::FX_ALL, world::fx.spot = world::FX_HOOD;
         world::fx.stream = true, world::fx.interval = 3, world::fx.size = 1.0f;
         return world::EmitterLoaded(6);
     },
     [] { world::fx = g_chaosSave.fx; }},
    {"Funkenregen", "Shower of sparks", false, true,
     [] {
         world::fx.emitter = 2, world::fx.target = world::FX_ALL, world::fx.spot = world::FX_REAR;
         world::fx.stream = true, world::fx.interval = 2, world::fx.size = 1.0f;
         return world::EmitterLoaded(2);
     },
     [] { world::fx = g_chaosSave.fx; }},
    {"Polizei!", "Police!", false, false,
     [] {
         uintptr_t cop = 0;
         if (game::StartPursuit(cop) != game::COP_OK) return false;
         if (cop) PlaceRelative(cop, ChaosMe(), -45.0f, 0.0f);
         return true;
     },
     nullptr},
    {"Gegner vor dir", "Racers ahead", false, false,
     [] {
         uintptr_t me = ChaosMe();
         int n = 0;
         for (int i = 0; i < game::kMaxCars; ++i)
             if (InGroup(i, G_RACERS) && PlaceRelative(game::CarAt(i), me, 30.0f + 10.0f * (n / 2), (n % 2) ? 3.0f : -3.0f)) ++n;
         return n > 0;
     },
     nullptr},
    // v0.33 (appended so the saved ChaosOff bits keep their meaning)
    {"Gewitter", "Thunderstorm", false, true, [] { world::storm.on = true, world::storm.every = 4.0f, world::storm.dark = 1.0f; return true; },
     [] { world::storm = g_chaosSave.storm; }},
    {"Schwerkraft kippt", "Gravity tilts", false, true,
     [] {
         if (!g_tiltHooked) return false;
         static const int kDir[4] = {1, 2, 3, 7};
         g_tilt = kDir[rand() % 4], g_tiltWho = g_chaosHitMe ? 0 : 2;
         return true;
     },
     [] { g_tilt = g_chaosSave.tilt, g_tiltWho = g_chaosSave.tiltWho; }},
    {"Wolkenbruch", "Cloudburst", false, true,
     [] {
         world::rain.on = true, world::rain.amount = 1.0f, world::rain.wind = (std::max)(world::rain.wind, 7.0f);
         world::rain.windDir = (float)(rand() % 360);
         return true;
     },
     [] { world::rain = g_chaosSave.rain; }},
    {"Schneesturm", "Blizzard", false, true,
     [] {
         world::snow.on = true, world::snow.amount = 1.0f, world::snow.settle = 6.0f, world::snow.slip = 0.40f;
         world::storm.on = true, world::storm.every = 12.0f;
         world::snow.windDir = (float)(rand() % 360);
         return true;
     },
     [] { world::snow = g_chaosSave.snow, world::storm = g_chaosSave.storm; }},
};
constexpr int kChaosCount = (int)(sizeof(kChaos) / sizeof(kChaos[0]));

void ChaosStop() {
    if (g_chaosCur >= 0 && kChaos[g_chaosCur].stop) kChaos[g_chaosCur].stop();
    g_chaosCur = -1;
}

// render thread, every frame
void ChaosFrame() {
    uintptr_t me = game::PlayerCar();
    int tick = util::ReadOr<int>(game::kSimTick, 0);
    bool race = me && !replay::ControlsActive();
    if (!g_chaos || !race || me != g_chaosCar || tick < g_chaosLastTick) {  // off, no race, new car or race restart
        ChaosStop();
        g_chaosCar = race ? me : 0;
        g_chaosNext = tick + (int)(g_chaosEvery * 60.0f);
        g_chaosLastTick = tick;
        if (!g_chaos || !race) return;
    }
    g_chaosLastTick = tick;
    if (g_chaosCur >= 0 && tick >= g_chaosEnd) ChaosStop();
    if (!g_chaosNow && tick < g_chaosNext) return;
    g_chaosNow = false;
    ChaosStop();
    g_chaosNext = tick + (int)(g_chaosEvery * 60.0f);
    ChaosSaveState();
    static int recent[3] = {-1, -1, -1};  // none of the last three comes straight back (as long as enough are left)
    int usable = 0;
    for (int k = 0; k < kChaosCount; ++k)
        if (!(g_chaosOff & (1u << k)) && (!kChaos[k].hitsMe || g_chaosHitMe)) ++usable;
    for (int tries = 0; tries < 24; ++tries) {
        int k = rand() % kChaosCount;
        const ChaosFx& e = kChaos[k];
        if ((g_chaosOff & (1u << k)) || (e.hitsMe && !g_chaosHitMe)) continue;
        if (usable > 4 && tries < 20 && (k == recent[0] || k == recent[1] || k == recent[2])) continue;
        if (!e.start()) continue;
        recent[2] = recent[1], recent[1] = recent[0], recent[0] = k;
        g_chaosCur = e.timed ? k : -1;
        g_chaosEnd = tick + (int)(g_chaosDur * 60.0f);
        g_menu.Notify("CHAOS: %s", S.lang == 1 ? e.de : e.en);
        util::Log("Chaos: %s", e.de);
        return;
    }
}

void ChaosEffectsPage(Menu& m) {
    m.Title(L("CHAOS-EFFEKTE", "CHAOS EFFECTS"));
    for (int k = 0; k < kChaosCount; ++k) {
        bool on = !(g_chaosOff & (1u << k));
        const ChaosFx& e = kChaos[k];
        std::string label = S.lang == 1 ? e.de : e.en;
        if (e.hitsMe) label += L(" (trifft dich)", " (hits you)");
        if (m.Toggle(label.c_str(), on)) {
            g_chaosOff = on ? g_chaosOff & ~(1u << k) : g_chaosOff | (1u << k);
            SaveSettings();
        }
    }
}

void ChaosSection(Menu& m) {
    m.Section("CHAOS");
    if (m.Toggle(L("Chaos-Modus", "Chaos mode"), g_chaos,
                 L("Alle paar Sekunden Spielzeit passiert etwas Zufälliges aus den Bausteinen des Menüs: Schwerkraft, Zeit, Kraftfeld, Orbit, Hüpfen, Reifenplatzer, Nebel, Nacht, Feuer, Polizei, ... Zeitlich begrenzte Effekte werden danach wieder zurückgenommen. Ein Replay danach weicht ab.",
                   "Every few seconds of game time something random happens, built from the menu's blocks: gravity, time, force field, orbit, bouncing, flat tyres, fog, night, fire, police, ... Timed effects are undone afterwards. A replay afterwards will deviate.")) &&
        !g_chaos)
        ChaosStop();
    m.Float(L("Alle", "Every"), g_chaosEvery, 5.0f, 120.0f, 5.0f, "%.0f s");
    m.Float(L("Dauer", "Duration"), g_chaosDur, 3.0f, 60.0f, 1.0f, "%.0f s", L("Wie lange ein zeitlich begrenzter Effekt läuft.", "How long a timed effect lasts."));
    m.Toggle(L("Effekte auf dich", "Effects on you"), g_chaosHitMe, L("Reifenplatzer, Abflug, du hüpfst mit.", "Flat tyre, lift-off, you bounce too."));
    m.Sub(L("Effekte auswählen", "Choose effects"), ChaosEffectsPage);
    if (g_chaos && m.Action(L("Nächster Effekt jetzt", "Next effect now"))) g_chaosNow = true;
}

// ------------------------------------------------------------------------------ victory fireworks
double g_fwStart = -1;  // wall clock of the running show
int g_fwShots = 0;

void FireworksStart() {
    g_fwStart = util::Seconds();
    g_fwShots = 0;
    util::Log("Siegerfeuerwerk");
}

// render thread: watches your place on the final lap and fires ~14 shots over 6 seconds
void FireworksFrame() {
    static uintptr_t lastCar = 0;
    static int lastPlace = -1, lastClock = 0;
    static bool fired = false;  // one show per race: the place can flicker while the results are built
    uintptr_t me = game::PlayerCar();
    int place = me ? game::PlayerFinishPlace() : -1;
    int clock = util::ReadOr<int>(game::kRaceClockTicks, 0);
    if (me != lastCar || clock < lastClock) lastCar = me, lastPlace = place, fired = false;  // new race, restart or car swap
    lastClock = clock;
    if (g_fireworks && !fired && place >= 0 && lastPlace < 0 && (place == 0 || (g_fireworksPodium && place <= 2))) {
        fired = true;
        FireworksStart();
    }
    lastPlace = place;
    if (g_fwStart < 0) return;
    if (!me) {
        g_fwStart = -1;
        return;
    }
    const int kShots = 14;
    double t = util::Seconds() - g_fwStart;
    while (g_fwShots < kShots && t >= g_fwShots * 0.42) {
        static const int kEm[3] = {17, 18, 16};  // Burst, Bomb sparks, Explosion
        int em = kEm[(g_fwShots + rand() % 2) % 3];
        float fwd = Rand(8.0f, 30.0f), up = Rand(9.0f, 16.0f), side = Rand(-10.0f, 10.0f);
        world::FxShot(em, fwd, up, side, em == 16 ? 6 : 30, Rand(1.6f, 2.6f));
        if (g_fwShots % 3 == 2) world::FxShot(18, fwd, up, side, 25, 1.2f);  // a second layer of sparks now and then
        ++g_fwShots;
    }
    if (g_fwShots >= kShots) g_fwStart = -1;
}

void RacePage(Menu& m) {
    m.Title(L("RENNEN", "RACE"));
    m.Section(L("ABLAUF", "RACE FLOW"));
    if (m.Action(L("Sofort als Erster ins Ziel", "Finish first right now"),
                 L("Meldet alle fehlenden Runden mit der aktuellen Rennzeit und beendet das Rennen. Die KI bekommt hochgerechnete Zeiten - du bist vorn. Nicht in Knockout, Cop- und Online-Rennen.",
                   "Registers all missing laps at the current race time and ends the race. The AI gets extrapolated times - you are ahead. Not in knockout, cop or online races."))) {
        switch (game::FinishRaceFirst()) {
        case game::FIN_OK: m.Notify(L("Sieg!", "Victory!")); break;
        case game::FIN_LATE: m.Notify(L("Im Ziel - aber jemand war schneller", "Finished - but someone was faster")); break;
        case game::FIN_MODE: m.Notify(L("Geht in diesem Modus nicht", "Not in this mode")); break;
        case game::FIN_DONE: m.Notify(L("Schon im Ziel oder ausgeschieden", "Already finished or out")); break;
        case game::FIN_TOOEARLY: m.Notify(L("Erst nach dem Start", "Only after the start")); break;
        default: m.Notify(L("Kein Rennen", "No race")); break;
        }
    }
    if (m.Toggle(L("Rennuhr anhalten", "Freeze race clock"), g_freezeRaceClock,
                 L("Friert die Rennzeit ein - frühestens bei 0:10, denn vorher lässt das Spiel kein Zurücksetzen des Autos zu.",
                   "Freezes the race time - from 0:10 at the earliest, before that the game does not allow resetting the car.")))
        g_frozenRaceClock = -1;
    RaceFlowItems(m);

    m.Section(L("GEGNER-KI", "OPPONENT AI"));
    m.Toggle(L("Alle KI anhalten", "Freeze all AI"), g_freezeAI,
             L("Der Schalter freezeCops ohne Patch: Gegner bremsen bis zum Stillstand, Cops bleiben passiv. Bleibt über Neustarts an, bis du ihn ausschaltest.",
               "The freezeCops switch without the patch: racers brake to a stop, cops stay passive. Stays on across restarts until you switch it off."));
    m.Toggle(L("Gummiband aus", "No rubber banding"), g_glueSlow.active,
             L("Setzt Racer.Glue.slowdown und .speedup auf 0: Die KI bremst nicht mehr ab, wenn sie führt, und holt nicht mehr künstlich auf.",
               "Sets Racer.Glue.slowdown and .speedup to 0: the AI no longer slows down when leading or catches up artificially."));
    g_glueFast.active = g_glueSlow.active;
    LiveFloat(m, L("KI-Tempo", "AI speed"), game::AI_OVERALL_SPEED, 0.3f, 1.5f, 0.01f, "x%.2f",
              L("Racer.OverallSpeedFactor der aktuellen Schwierigkeit. Gilt bis zum nächsten Rennstart.", "Racer.OverallSpeedFactor of the current difficulty. Valid until the next race start."));
    LiveFloat(m, L("Gummiband: Abbremsen", "Rubber band: slow down"), game::AI_GLUE_SLOWDOWN, -1.0f, 1.0f, 0.01f, "%.2f", "Racer.Glue.slowdown (live).");
    LiveFloat(m, L("Gummiband: Aufholen", "Rubber band: catch up"), game::AI_GLUE_SPEEDUP, -1.0f, 1.0f, 0.01f, "%.2f", "Racer.Glue.speedup (live).");

    m.Section(L("STRECKE", "TRACK"));
    char buf[64];
    std::snprintf(buf, sizeof buf, "%d", game::RaceLaps());
    m.Info(L("Runden", "Laps"), buf);
    m.Info(L("Typ", "Type"), game::IsRaceTrackLoop() ? L("Rundkurs", "Circuit") : L("Sprint (A nach B)", "Point to point"));
    std::snprintf(buf, sizeof buf, "%d / %d", game::TrackNode(), game::TrackNodeCount());
    m.Info(L("Streckenabschnitt", "Track section"), buf,
           L("Geladen sind immer nur drei Abschnitte um die Kamera. Der Teleport lädt den Zielabschnitt vorher nach.",
             "Only three sections around the camera are loaded. The teleport loads the target section first."));
    m.Section(L("SIEGERFEUERWERK", "VICTORY FIREWORKS"));
    if (m.Toggle(L("Siegerfeuerwerk", "Victory fireworks"), g_fireworks,
                 L("Gewinnst du ein Rennen, schießt das Spiel ein paar Sekunden lang seine eigenen Partikel-Effekte (Burst, Bomben-Funken, Explosion) über deinem Auto in den Himmel.",
                   "When you win a race the game fires its own particle effects (burst, bomb sparks, explosion) into the sky above your car for a few seconds.")))
        SaveSettings();
    if (g_fireworks && m.Toggle(L("  auch für Platz 2 und 3", "  also for 2nd and 3rd"), g_fireworksPodium)) SaveSettings();
    if (game::PlayerCar() && m.Action(L("Feuerwerk jetzt testen", "Test fireworks now"))) FireworksStart();
    ChaosSection(m);
}

void JukeboxPage(Menu& m) {
    m.Title(L("SPRACH-JUKEBOX", "SPEECH JUKEBOX"));
    static audio::SpeechBank banks[450];
    static const char* names[450];
    static int n = 0;
    static DWORD at = 0;
    if (!n || GetTickCount() - at > 3000) {  // the table only changes when a race loads
        n = audio::SpeechBanks(banks, 450);
        for (int i = 0; i < n; ++i) names[i] = banks[i].label;
        at = GetTickCount();
    }
    if (!audio::SpeechReady() || n == 0) {
        m.Info("Status", L("keine Sprachbänke geladen (nur im Rennen)", "no speech banks loaded (race only)"));
        return;
    }
    static int sel = 0, line = 0;
    static bool interrupt = true;
    if (sel >= n) sel = 0;
    int total = 0;
    for (int i = 0; i < n; ++i) total += banks[i].lines;
    m.Info(L("Geladen", "Loaded"), F("%d %s, %d %s", n, L("Bänke", "banks"), total, L("Aufnahmen", "recordings")).c_str());
    if (m.List(L("Sprachbank", "Speech bank"), sel, names, n,
               L("Namen aus spchbnks.ini/location.ini. Die Zahl vorn ist die Polizeieinheit (19, 27, 31, 46), rtr = Heli, disp = Zentrale.",
                 "Names from spchbnks.ini/location.ini. The leading number is the police unit (19, 27, 31, 46), rtr = helicopter, disp = dispatch.")))
        line = 0;
    int lines = banks[sel].lines;
    if (line >= lines) line = 0;
    int shown = line + 1;
    if (m.Int(L("Aufnahme", "Recording"), shown, 1, lines, 1, F("%%d / %d", lines).c_str())) line = shown - 1;
    int heard = audio::HeardCount(banks[sel].row, line);
    m.Info(L("Vom Spiel gewählt", "Picked by the game"),
           heard ? F("%d×", heard).c_str() : L("noch nie", "never yet"),
           F(L("Zählt mit, welche Aufnahmen das Spiel selbst abspielt (auch bei stummem Funk), über alle Sitzungen in scripts\\HP2Menu_speech.tsv. In dieser Bank: %d von %d schon vorgekommen. Insgesamt: %d Aufnahmen. „Noch nie“ heißt nur: bisher nicht - kein Beweis, dass sie ungenutzt ist.",
               "Counts which recordings the game itself plays (also with the radio muted), across sessions in scripts\\HP2Menu_speech.tsv. In this bank: %d of %d so far. Overall: %d recordings. \"Never yet\" only means so far - no proof it is unused."),
             audio::HeardLines(banks[sel].row, lines), lines, audio::HeardTotal()).c_str());
    static bool onlyNew = false;
    m.Toggle(L("Zufall: nur nie gewählte", "Random: never picked only"), onlyNew,
             L("„Zufällige Aufnahme“ nimmt nur Aufnahmen, die das Spiel bisher nie selbst abgespielt hat.", "\"Random recording\" only takes recordings the game has never played itself so far."));
    m.Toggle(L("Laufende Sprache unterbrechen", "Interrupt current speech"), interrupt, L("Aus = hinten anstellen.", "Off = queue behind."));
    if (m.Action(L("Abspielen", "Play")))
        m.Notify("%s", audio::PlaySpeech(banks[sel].row, line, interrupt) ? F("%s %d/%d", names[sel], line + 1, lines).c_str() : L("Ging nicht", "Failed"));
    if (m.Action(L("Nächste Aufnahme abspielen", "Play next recording"))) {
        line = (line + 1) % lines;
        m.Notify("%s", audio::PlaySpeech(banks[sel].row, line, interrupt) ? F("%s %d/%d", names[sel], line + 1, lines).c_str() : L("Ging nicht", "Failed"));
    }
    if (m.Action(L("Zufällige Aufnahme", "Random recording"))) {
        sel = rand() % n;
        line = rand() % banks[sel].lines;
        for (int tries = 0; onlyNew && tries < 400 && audio::HeardCount(banks[sel].row, line) > 0; ++tries)
            sel = rand() % n, line = rand() % banks[sel].lines;
        m.Notify("%s", audio::PlaySpeech(banks[sel].row, line, interrupt) ? F("%s %d/%d", names[sel], line + 1, banks[sel].lines).c_str() : L("Ging nicht", "Failed"));
    }
    if (m.Action(L("Stopp", "Stop"), L("Leert den Sprach-Stream (auch Ansager).", "Clears the speech stream (announcer too).")))
        audio::StopSpeech();
}

void CutSpeechPage(Menu& m) {
    m.Title(L("GESTRICHENE SPRACHE", "CUT SPEECH"));
    const audio::CutSpeech& c = audio::Cut();
    if (c.banks.empty() && !c.cutLocBanks) {
        m.Info("Status", L("speechdr.viv nicht gefunden", "speechdr.viv not found"));
        return;
    }
    m.Info(L("Im Spiel", "In the game"), F("%d %s · %d %s · ~%d min", c.shippedBanks, L("Bänke", "banks"), c.shippedLines, L("Aufnahmen", "recordings"), c.shippedSecs / 60).c_str(),
           L("Was die PC-Fassung mit Ton ausliefert.", "What the PC version ships with audio."));
    m.Info(L("Gestrichen", "Cut"), F("%d %s · %d %s · ~%d min", (int)c.banks.size() + c.cutLocBanks, L("Bänke", "banks"), c.cutLines, L("Aufnahmen", "recordings"), c.cutSecs / 60).c_str(),
           L("Der Sprach-Index speechdr.viv führt diese Bänke in Ordnern namens „unused“. Ihr Ton fehlt in der PC-Fassung, übrig sind nur Name, Anzahl der Aufnahmen und Größe (daraus die geschätzte Dauer). Abspielen geht deshalb nicht.",
             "The speech index speechdr.viv keeps these banks in folders named \"unused\". Their audio is missing from the PC version; only the name, number of recordings and size (hence the estimated length) are left. So they cannot be played."));
    m.Info(L("Davon Ortsangaben", "Of which locations"), F("%d %s", c.cutLocBanks, L("Bänke (z. B. Prison, Casino, SkiMountain, Airport)", "banks (e.g. Prison, Casino, SkiMountain, Airport)")).c_str(),
           L("Orte, die die Polizei im Funk nennen sollte, aber auf keiner fertigen Strecke vorkommen. Die volle Liste erzeugt tools\\cut_speech.py.", "Places the police were meant to call out on the radio that appear on no finished track. tools\\cut_speech.py writes the full list."));
    if (c.banks.empty()) return;
    static int sel = 0;
    static std::vector<const char*> names;
    if (names.size() != c.banks.size()) {
        names.clear();
        for (auto& b : c.banks) names.push_back(b.name);
    }
    if (sel >= (int)names.size()) sel = 0;
    m.List(L("Funk & Ansager", "Radio & announcer"), sel, names.data(), (int)names.size(),
           L("19/27/31/46 = Polizeieinheiten, Disp = Zentrale, Rtr/Rotor = Hubschrauber, Sup = Einsatzleiter. Ohne Präfix: Ansager und Menü (z. B. easterEgg, unlockCar, courseRecord, trackNames).",
             "19/27/31/46 = police units, Disp = dispatch, Rtr/Rotor = helicopter, Sup = supervisor. No prefix: announcer and menu (e.g. easterEgg, unlockCar, courseRecord, trackNames)."));
    const auto& b = c.banks[sel];
    m.Info(L("Aufnahmen", "Recordings"), F("%d · ~%d s", b.lines, b.secs).c_str());
}

std::string MinSec(int ms) {
    if (ms < 0) ms = 0;
    return F("%d:%02d", ms / 60000, ms / 1000 % 60);
}

void AudioPage(Menu& m) {
    m.Title(L("AUDIO & MUSIK", "AUDIO & MUSIC"));
    m.Section(L("MUSIK", "MUSIC"));
    audio::Song song;
    bool playing = audio::CurrentSong(song);
    if (!playing) {
        m.Info(L("Titel", "Track"), L("keine Musik", "no music"));
    } else {
        m.Info(L("Titel", "Track"), song.title[0] ? song.title : "-");
        m.Info(L("Interpret", "Artist"), song.artist[0] ? song.artist : "-");
        if (song.album[0]) m.Info("Album", song.album);
        m.Info(L("Zeit", "Time"), song.totalMs > 0 ? F("%s / %s", MinSec(song.elapsedMs).c_str(), MinSec(song.totalMs).c_str()).c_str() : "-");
        m.Info(L("Wiedergabe", "Playing"), F("%s, %s %d %s %d", song.mode == -1 ? L("Menü-Musik", "menu music") : L("Rennmusik", "race music"),
                                             L("Titel", "track"), song.index + 1, L("von", "of"), song.total).c_str());
    }
    const char* noMusic = L("Gerade läuft keine Musik", "No music is playing right now");
    if (m.Action(L("Nächster Titel", "Next track"), L("Der Zufallsplayer des Spiels sucht den nächsten Titel aus.", "The game's own shuffle picks the next track.")))
        m.Notify(audio::RequestTrack(-1) ? L("Nächster Titel", "Next track") : noMusic);
    if (m.Action(L("Vorheriger Titel", "Previous track"), L("Der zuletzt gespielte Titel (das Menü merkt sich den Verlauf).", "The track played before (the menu keeps the history).")))
        m.Notify(audio::PreviousTrack() ? L("Vorheriger Titel", "Previous track") : noMusic);
    if (m.Action(L("Titel neu starten", "Restart track")))
        m.Notify(audio::RequestTrack(song.index) ? L("Von vorn", "From the top") : noMusic);
    static std::string labels[50];
    static const char* names[50];
    int n = audio::TrackCount();
    for (int i = 0; i < n; ++i) {
        char b[200];
        labels[i] = audio::TrackLabel(i, b, sizeof(b)) ? b : F("%d. -", i + 1);
        names[i] = labels[i].c_str();
    }
    if (n > 0) {
        static int pick = -1;
        if (pick < 0 || pick >= n) pick = playing && song.index >= 0 && song.index < n ? song.index : 0;
        m.List(L("Titel auswählen", "Pick track"), pick, names, n, L("Alle Titel aus music.ini. Mit dem Punkt darunter abspielen.", "Every track from music.ini. Play it with the item below."));
        if (m.Action(L("Ausgewählten Titel spielen", "Play selected track"), L("Über den Player des Spiels, sofort.", "Through the game's own player, right away.")))
            m.Notify("%s", audio::RequestTrack(pick) ? names[pick] : noMusic);
    }
    m.Toggle(L("Titel wiederholen", "Repeat track"), audio::repeat, L("Nach dem Ende kommt derselbe Titel noch mal.", "The same track comes again when it ends."));

    m.Section(L("LAUTSTÄRKE", "VOLUME"), L("Die fünf Regler aus den Audio-Optionen des Spiels, live. Werden mit dem Profil gespeichert.",
                                             "The five sliders from the game's audio options, live. Saved with the profile."));
    static const char* const kChDe[] = {"Menü-Musik", "Rennmusik", "Motor", "Sprache & Funk", "Effekte"};
    static const char* const kChEn[] = {"Menu music", "Race music", "Engine", "Speech & radio", "Effects"};
    for (int ch = 0; ch < audio::CH_COUNT; ++ch) {
        int v = audio::Volume(ch);
        if (v < 0) continue;
        float pct = (float)std::lround(v * 100.0f / 127.0f);
        if (m.Float(S.lang == 1 ? kChDe[ch] : kChEn[ch], pct, 0.0f, 100.0f, 5.0f, "%.0f %%",
                    ch == audio::CH_ENGINE ? L("Nur dein Motor. Gegner-Motoren laufen über Effekte.", "Your own engine only. Opponent engines use Effects.")
                    : ch == audio::CH_VOICE ? L("Polizeifunk und Ansagen. 0 % = alles stumm.", "Police radio and announcer. 0 % = all silent.") : nullptr))
            audio::SetVolume(ch, (int)std::lround(pct * 127.0f / 100.0f));
    }

    m.Section(L("MOTOR", "ENGINE"));
    int types = audio::EngineTypes();
    if (types > 0) {
        static const char* engNames[65];
        engNames[0] = L("eigener des Autos", "the car's own");
        int cnt = types > 64 ? 64 : types;
        for (int t = 0; t < cnt; ++t) engNames[t + 1] = audio::EngineName(t);
        int sel = audio::engine.donor + 1;
        if (sel < 0 || sel > cnt) sel = 0;
        if (m.List(L("Motorsound von", "Engine sound from"), sel, engNames, cnt + 1,
                   L("Lädt beim nächsten Rennstart die Motor-Sounds eines anderen Autos für dich (audio\\sfx\\car.ini). Fahrphysik und Drehzahl bleiben deine.",
                     "Loads another car's engine sounds for you at the next race start (audio\\sfx\\car.ini). Physics and rpm stay yours.")))
            audio::engine.donor = sel - 1, m.Notify(L("Gilt ab dem nächsten Rennstart", "Applies from the next race start"));
    }
    m.Float(L("Tonhöhe", "Pitch"), audio::engine.pitch, 0.5f, 2.0f, 0.05f, "x%.2f",
            L("Verschiebt den ganzen Motorsound (Grundton in Cent). Die Physik bleibt unberührt.", "Shifts the whole engine sound (base offset in cents). Physics stay untouched."));
    m.Float(L("Tonhöhe mit Drehzahl", "Pitch with rpm"), audio::engine.sweep, 0.5f, 2.0f, 0.05f, "x%.2f",
            L("Wie stark der Ton mit der Drehzahl steigt (Bend-Bereich). Experimentell.", "How much the pitch rises with rpm (bend range). Experimental."));
    if (m.Toggle(L("Fix: Motor bei leiser Lautstärke", "Fix: engine at low volume"), audio::engine.fix,
                 L("Spielfehler: Der Motor rechnet seine Lautstärke mehrmals in ganzen Zahlen. Unter ca. einem Viertel werden die leisen Schichten zu 0 und das Spiel schaltet sie ab (Leerlauf weg, teils ganz stumm). Der Fix hält den Eingangspegel auf mindestens den Wert darunter. In der INI.",
                   "Game bug: the engine works out its volume in whole numbers several times. Below about a quarter the quiet layers become 0 and the game stops them (idle gone, sometimes silent). The fix keeps the input level at least at the value below. Saved in the INI.")))
        SaveSettings();
    if (audio::engine.fix && m.Int(L("Mindestpegel", "Minimum level"), audio::engine.fixLevel, 4, 30, 1, "%d",
                                   L("11 = in der Nachrechnung aller 20 Motoren nie ganz stumm. Höher = leiser Motor wird lauter.",
                                     "11 = never fully silent in a simulation of all 20 engines. Higher = a quiet engine gets louder.")))
        SaveSettings();

    m.Section(L("POLIZEI & SPRACHE", "POLICE & SPEECH"));
    if (m.Toggle(L("Polizeifunk stumm", "Mute police radio"), audio::mutePoliceRadio,
                 L("Nur der Funk (Polizei, Zentrale, Ortsangaben). Ansager, Auto- und Streckenbeschreibungen und \"Busted\" bleiben. In der INI.",
                   "Only the radio (police, dispatch, locations). Announcer, car and track descriptions and \"Busted\" stay. Saved in the INI.")))
        SaveSettings();
    static const char* const kSirenDe[] = {"wie im Spiel", "stumm", "immer an"};
    static const char* const kSirenEn[] = {"as in game", "silent", "always on"};
    int siren = audio::SirenMode();
    if (m.List(L("Sirenen-Ton (dein Auto)", "Siren sound (your car)"), siren, S.lang == 1 ? kSirenDe : kSirenEn, audio::SIREN_COUNT,
               L("Nur der Ton deiner Sirene, das Blaulicht bleibt, wie es ist. \"Immer an\" geht auch mit normalen Autos (SIREN.BNK ist immer geladen) und unterdrückt dann die Hupe.",
                 "Only your siren's sound; the light bar stays as it is. \"Always on\" also works on normal cars (SIREN.BNK is always loaded) and then blocks the horn.")))
        m.Notify("%s", audio::SetSiren(siren) ? (S.lang == 1 ? kSirenDe : kSirenEn)[siren] : L("Ging nicht", "Failed"));
    m.Sub(L("Gestrichene Sprache", "Cut speech"), CutSpeechPage,
          L("Über 3 Stunden Funk, Ansagen und Ortsnamen stehen noch im Sprach-Index, ihr Ton wurde für die PC-Fassung entfernt. Hier die Liste.",
            "Over 3 hours of radio, announcements and place names are still listed in the speech index; their audio was removed from the PC version. Here is the list."));
    if (audio::SpeechReady()) m.Sub(L("Sprach-Jukebox", "Speech jukebox"), JukeboxPage, L("Jede Aufnahme des Spiels abspielen: Polizeifunk, Zentrale, Ortsangaben, Ansager.", "Play any recording in the game: police radio, dispatch, locations, announcer."));
    else m.Info(L("Sprach-Jukebox", "Speech jukebox"), L("im Rennen verfügbar", "available in a race"));

    uintptr_t car = game::PlayerCar();
    if (car) {
        m.Section(L("UMGEBUNG", "ENVIRONMENT"));
        int z = audio::Zone(car);
        m.Info(L("Akustikzone", "Acoustic zone"), F("%d - %s", z, audio::ZoneName(z, S.lang == 1)).c_str(),
               L("Steht in jeder Bodenfläche der Strecke (mesh.sim) und schaltet den Hall des Spiels. 4 = Tunnel/überdacht.",
                 "Stored in every ground face of the track (mesh.sim) and switches the game's reverb. 4 = tunnel/covered."));
    }
}

void Overlay3DPage(Menu& m) {
    m.Title(L("3D-ANZEIGEN", "3D OVERLAYS"));
    auto& c = overlay3d::cfg;
    if (!overlay3d::Installed()) m.Info("Status", L("Hook nicht aktiv (siehe Log)", "hook not active (see log)"));
    else if (overlay3d::Any())
        m.Info(L("Gezeichnet", "Drawn"), F(L("%d Pfade · %d Flächen/Linien", "%d paths · %d faces/lines"), overlay3d::LastPaths(), overlay3d::LastPrims()).c_str(),
               L("Was im letzten Bild der Welt gezeichnet wurde. 0 = nicht im Rennen oder nichts in Reichweite.",
                 "What was drawn in the last world frame. 0 = not in a race or nothing in range."));
    m.Section(L("ANZEIGEN", "SHOW"));
    m.Toggle(L("KI-Fahrpfade", "AI paths"), c.paths,
             L("Der Pfad, dem jedes Auto mit KI-Fahrpfad folgt - so wie das Spiel ihn selbst voraus abfragt. Grün = du, Orange = Gegner, Blau = Cops. Verkehr hat keinen eigenen Pfad.",
               "The path every car with an AI route follows - sampled ahead the way the game does it itself. Green = you, orange = racers, blue = cops. Traffic has no path of its own."));
    m.Float(L("Länge voraus", "Length ahead"), c.pathLen, 20.0f, 400.0f, 10.0f, "%.0f m",
            L("Wie weit die Pfade nach vorne gezeichnet werden.", "How far ahead the paths are drawn."));
    m.Toggle(L("Straßenränder (dein Auto)", "Road edges (your car)"), c.edges,
             L("Die Ränder der Fahrbahn, wie die KI sie kennt - für das Auto, das du gerade fährst oder beobachtest. Weiß.",
               "The edges of the road as the AI knows them - for the car you drive or watch. White."));
    m.Toggle(L("Cop-Radien", "Cop radii"), c.copRadius,
             L("Um jeden Cop: rot = Verhaftungsradius, gelb = Bedrohungsradius (hält den Countdown an). Die Werte kommen live aus dem AI-System des Spiels (racetune.ini) und lassen sich unter Polizei → Cop-Parameter ändern.",
               "Around every cop: red = bust radius, yellow = threat radius (holds the countdown). The values come live from the game's AI system (racetune.ini) and can be changed under Police → Cop parameters."));
    m.Toggle(L("Auto-Rahmen + Tempo-Pfeil", "Car boxes + speed arrow"), c.boxes,
             L("Ein Rahmen aus den car.ini-Maßen jedes Autos, der weiße Pfeil zeigt, wo das Auto in einer Sekunde ist.",
               "A box from each car's car.ini dimensions; the white arrow shows where the car will be in one second."));
    m.Section(L("DARSTELLUNG", "LOOK"));
    m.Toggle(L("Durch Wände sichtbar", "Visible through walls"), c.xray,
             L("Aus = Linien verschwinden hinter Häusern und Hügeln wie echte Objekte (Tiefenpuffer des Spiels). An = immer sichtbar.",
               "Off = lines hide behind houses and hills like real objects (the game's depth buffer). On = always visible."));
}

// how the game's traffic controller fills the road; shown with the other traffic actions
void TrafficItems(Menu& m) {
    const bool de = S.lang == 1;
    int active = 0, pool = world::TrafficCount(&active);
    static const char* const kDensDe[] = {"wie im Spiel", "wenig (alle 25 s)", "viel (alle 5 s)", "dicht (alle 2 s)", "extrem (0,7 s)"};
    static const char* const kDensEn[] = {"as in the game", "sparse (every 25 s)", "busy (every 5 s)", "dense (every 2 s)", "extreme (0.7 s)"};
    m.List(L("Verkehrsdichte", "Traffic density"), world::traffic.density, de ? kDensDe : kDensEn, 5,
           (std::string(L("Wie oft der Verkehrs-Controller des Spiels ein freies Auto einsetzt (Intervall, Spiel: 5-20 s je nach Einstellung und Teilnehmerzahl). Mehr als die Autos im Pool gibt es nicht - der Pool entsteht beim Rennstart aus der Verkehrs-Einstellung. Jetzt: ",
                          "How often the game's traffic controller puts a free car on the road (interval, game: 5-20 s depending on the setting and field size). There are never more cars than in the pool - it is created at race start from the traffic setting. Now: ")) +
            (pool >= 0 ? F(L("%d von %d unterwegs", "%d of %d on the road"), active, pool) : std::string(L("kein Verkehr", "no traffic"))) + ".").c_str());
    static const char* const kDirDe[] = {"wie im Spiel", "alle mit dir", "alle entgegen"};
    static const char* const kDirEn[] = {"as in the game", "all your way", "all oncoming"};
    m.List(L("Verkehrsrichtung", "Traffic direction"), world::traffic.direction, de ? kDirDe : kDirEn, 3,
           L("Das Spiel würfelt für jedes neue Verkehrsauto die Richtung. Gilt für neu eingesetzte Autos - „Verkehr neu verteilen“ wendet es sofort an.",
             "The game rolls the direction for every new traffic car. Applies to newly placed cars - \"Redistribute traffic\" applies it right away."));
    if (m.Action(L("Verkehr neu verteilen", "Redistribute traffic"),
                 L("Parkt alle Verkehrsautos (sie verschwinden) - das Spiel setzt sie nach seiner Wartezeit mit den aktuellen Einstellungen neu ein.",
                   "Parks every traffic car (they disappear) - the game puts them back after its cooldown with the current settings.")))
        world::RespawnTraffic(), m.Notify(L("Verkehr wird neu verteilt", "Redistributing traffic"));
}

bool Percent(Menu& m, const char* label, float& v, int most, const char* desc = nullptr);

void VehicleLightsSection(Menu& m) {
    const bool de = S.lang == 1;
    unsigned hooks = world::Installed();
    if (hooks & 6) m.Section(L("LICHTER", "LIGHTS"));
    if (hooks & 2) {
        static const char* const kHeadDe[] = {"aus (wie im Spiel)", "dein Auto", "alle Autos"};
        static const char* const kHeadEn[] = {"off (as in the game)", "your car", "all cars"};
        m.List(L("Scheinwerfer", "Headlights"), world::vis.headlights, de ? kHeadDe : kHeadEn, 3,
               L("Alle Autos haben Lampen, auch Verkehr und Polizei. Im PC-Spiel bleiben sie immer aus. Bei Dunkelheit werfen sie dazu Licht auf die Strecke (Schalter darunter).",
                 "Every car has lamps, traffic and police too. In the PC game they always stay off. In the dark they also throw light onto the track (switch below)."));
        {
            bool ch = m.Toggle(L("Licht auf der Strecke", "Light on the track"), world::lamps.on,
                               L("Scheinwerfer beleuchten Straße, Wände und Bäume, je dunkler, desto mehr. Bei Tag sieht man nichts davon. Schatten wirft das Licht nicht.",
                                 "Headlights light up the road, walls and trees, the darker the more. By day there is nothing to see. The light casts no shadows."));
            if (world::lamps.on) {
                ch |= Percent(m, L("  Wie hell", "  How bright"), world::lamps.power, 200);
                ch |= m.Float(L("  Reichweite", "  Reach"), world::lamps.reach, 20.0f, 150.0f, 5.0f, "%.0f m");
                ch |= m.Toggle(L("  Blaulicht auch", "  Police lights too"), world::lamps.cops, L("Der Lichtbalken der Polizei wirft Rot und Blau auf die Umgebung.", "The light bar of the police throws red and blue onto the surroundings."));
                static const char* const kSeeDe[] = {"aus", "Teile färben", "Tiefe prüfen", "alle Teile", "ohne Kegelform"};
                static const char* const kSeeEn[] = {"off", "colour the parts", "test the depth", "all parts", "no beam shape"};
                m.List(L("  Prüf-Ansicht", "  Test view"), lightcheck::view, de ? kSeeDe : kSeeEn, 5,
                       L("Zum Suchen dunkler Stellen. Teile färben: grün = bekommt Licht, blau = kein Licht reicht hin, rot = unbekanntes Material. Tiefe prüfen: gelb = richtig, rot = das Licht wird dort verworfen.",
                         "For finding dark places. Colour the parts: green = gets light, blue = no light reaches it, red = unknown material. Test the depth: yellow = right, red = the light is refused there."));
                ch |= m.Toggle(L("  Prüfbilder beim Screenshot", "  Test pictures with screenshots"), lightcheck::withShot,
                               L("Jeder Screenshot legt dazu 7 kleine Bilder und eine Liste aller Streckenteile in scripts\\HP2Menu_Light ab. Damit lässt sich eine dunkle Stelle genau untersuchen.",
                                 "Every screenshot also puts 7 small pictures and a list of all parts of the track into scripts\\HP2Menu_Light. With them a dark place can be examined closely."));
                if (!world::TrackIsDark()) m.Info(L("  Gerade", "  Right now"), L("zu hell - bei Nacht testen", "too bright - try it at night"));
            }
            if (ch) SaveSettings();
        }
        if (m.Toggle(L("Rücklichter und Bremslichter", "Tail lights and brake lights"), world::vis.tailLights,
                     L("Rote Rücklichter zusammen mit den Scheinwerfern. Der Verkehr bekommt dazu Bremslichter, auch bei Tag - im PC-Spiel hat er gar keine.",
                       "Red tail lights together with the headlights. The traffic also gets brake lights, by day too - in the PC game it has none at all.")))
            SaveSettings();
        m.Float(L("Scheinwerfer-Größe", "Headlight size"), world::vis.headSize, 0.5f, 6.0f, 0.25f, "x%.2f",
                L("Wie groß die Lampen leuchten. x1 sind die 0,2 m aus den Daten des Spiels.",
                  "How large the lamps glow. x1 is the 0.2 m from the game's own data."));
        m.Toggle(L("Volle Leuchtkraft", "Full brightness"), world::vis.headFull, L("Deckkraft 255 statt 128.", "Opacity 255 instead of 128."));
        m.Toggle(L("Lichthupe mit der Hupe", "Flash with the horn"), world::vis.hornFlash,
                 L("Wie auf der PS2: Hupen lässt deine Scheinwerfer aufblitzen. Sind sie schon an, wird beim Hupen Fernlicht daraus.",
                   "Like on the PS2: honking flashes your headlights. If they are already on, honking turns them into high beams."));
    }
    if (hooks & 4) {
        static const char* const kCopDe[] = {"mit Sirene (Original)", "alle Cop-Autos", "dein Auto"};
        static const char* const kCopEn[] = {"with siren (original)", "all cop cars", "your car"};
        m.List(L("Blaulicht ohne Sirene", "Police lights without siren"), world::vis.coplights, de ? kCopDe : kCopEn, 3,
               L("Lässt den Lichtbalken blinken, ohne die Sirene anzuschalten. Nur bei Autos mit Blaulicht-Daten (Cop-Wagen, auch deine Cop-Version). Bei angehaltener Simulation steht das Blinken.",
                 "Flashes the light bar without switching the siren on. Only for cars with police light data (cop cars, also your cop version). The flashing stops while the simulation is paused."));
    }
}

// a share 0..1 shown and changed in steps of 5 %
bool Percent(Menu& m, const char* label, float& v, int most, const char* desc) {
    int p = (int)(v * 100.0f + 0.5f);
    if (!m.Int(label, p, 0, most, 5, "%d %%", desc)) return false;
    v = p / 100.0f;
    return true;
}

void RainPage(Menu& m) {
    m.Title(L("REGEN EINSTELLEN", "RAIN SETUP"));
    world::RainState rs = world::RainInfo();
    bool ch = false;
    m.Section(L("TROPFEN", "DROPS"));
    ch |= m.Int(L("Tropfen höchstens", "Drops at most"), world::rain.maxDrops, 40, 1500, 20, "%d",
                L("Anteil am Partikel-Speicher (4096 Plätze für alles, im Original 450). Mehr = dichter. Die Effekte des Spiels behalten immer ihren Platz.", "Share of the particle pool (4096 slots for everything, 450 originally). More = denser. The game's own effects always keep their room."));
    ch |= m.Float(L("Blase", "Bubble"), world::rain.radius, 5.0f, 20.0f, 0.5f, "%.1f m",
                  L("Halbe Breite des Regen-Kastens um die Kamera (er liegt zum größten Teil vor ihr). Kleiner = dichter.", "Half width of the rain box around the camera (most of it lies in front). Smaller = denser."));
    ch |= m.Float(L("Fallgeschwindigkeit", "Fall speed"), world::rain.speed, 3.0f, 30.0f, 0.5f, "%.1f m/s");
    ch |= m.Float(L("Schlierenlänge", "Streak length"), world::rain.streak, 0.0f, 3.0f, 0.1f, "%.1f m",
                  L("Wie lang ein Tropfen im Stand als Strich ist. Das Menü setzt den Anfang jeder Schliere selbst (geprüft gegen die Rechnung des Spiels). 0 = wie das Spiel: nur die Bewegung eines Bildes, sehr kurz.",
                    "How long a drop is drawn as a line when standing still. The menu sets where each streak starts (checked against the game's own math). 0 = like the game: one frame of motion, very short."));
    ch |= m.Float(L("Kamera-Mitnahme", "Camera motion"), world::rain.motion, 0.0f, 2.0f, 0.1f, "%.1f",
                  L("Wie stark die Bewegung der Kamera die Schlieren zieht. 1 = echt: beim Fahren schießen die Tropfen auf dich zu, im Stand fallen sie gerade. 0 = immer gerade nach unten.",
                    "How much the camera's movement draws the streaks out. 1 = real: driving, the drops rush at you, standing still they fall straight. 0 = always straight down."));
    if (rs.streaks < 0) m.Info(L("Hinweis", "Note"), L("aus - Kamera-Rechnung passt nicht (Log)", "off - camera math does not match (log)"));
    ch |= m.Float(L("Tropfen-Dicke", "Drop width"), world::rain.size, 0.004f, 0.15f, 0.002f, "%.3f m");
    ch |= m.Float(L("Deckkraft", "Opacity"), world::rain.opacity, 0.1f, 1.0f, 0.05f, "%.2f",
                  L("Die Farbe kommt vom Licht der Szene (Nebelfarbe, auch bei Blitzen) - nachts sind die Tropfen dunkler.", "The colour comes from the scene's light (fog colour, also with lightning) - at night the drops are darker."));
    static const char* const kTex[] = {"0000", "0001", "0002", "0003", "0004", "0005", "0006", "0007", "0008", "0009", "0010",
                                       "0011", "0012", "0013", "0014", "0015", "0016", "0017", "0018", "0019", "0020"};
    auto TexName = [&](int t) { return t < 0 ? std::string(L("Wasser (Spiel)", "Water (game)")) : std::string("particle.fsh ") + kTex[t]; };
    ch |= m.Int(L("Textur", "Texture"), world::rain.art, -1, 20, 1, TexName(world::rain.art).c_str(),
                L("Welches Bild des Spiels zur Schliere gezogen wird. 0003 ist eine weiche Wolke, -1 nimmt das Bild der Wasser-Partikel.", "Which of the game's images is stretched into the streak. 0003 is a soft cloud, -1 takes the water particles' image."));
    m.Section(L("Spritzer auf der Kamera", "Splashes on the camera"));
    ch |= m.Toggle(L("Tropfen auf der Kamera", "Drops on the camera"), world::rain.lens);
    if (world::rain.lens) {
        ch |= m.Float(L("dazu pro Sekunde", "Extra per second"), world::rain.lensRate, 0.0f, 8.0f, 0.5f, "%.1f");
        ch |= m.Float(L("Größe", "Size"), world::rain.lensSize, 0.03f, 0.3f, 0.01f, "%.2f");
        ch |= m.Int(L("Textur", "Texture"), world::rain.lensArt, -1, 20, 1, TexName(world::rain.lensArt).c_str(),
                    L("-1 = der Spritzer der Wasser-Partikel (wenn die Strecke einen hat, sonst 0003).", "-1 = the water particles' splatter (if the track has one, else 0003)."));
        if (!rs.lensOk && rs.defOk) m.Info(L("Hinweis", "Note"), L("kein Spritzer-Bild gefunden", "no splatter image found"));
    }
    m.Section(L("GISCHT & KLANG", "SPRAY & SOUND"));
    if (world::rain.spray)
        ch |= m.Float(L("Stärke", "Strength"), world::rain.sprayAmt, 0.0f, 2.0f, 0.1f, "%.1f",
                      L("1 = so stark wie der nasse Asphalt des Spiels. Gewitter +60 %.", "1 = as strong as the game's own wet road. Storm +60 %."));
    if (world::rain.noise) {
        ch |= m.Float(L("Lautstärke", "Volume"), world::rain.noiseVol, 0.0f, 1.0f, 0.05f, "%.2f");
        std::string src = world::rain.noiseSfx < 0 ? (rs.loopSfx >= 0 ? F(L("Strecke: Klang %d", "track: sound %d"), rs.loopSfx) : std::string(L("Strecke (auto)", "track (auto)")))
                                                   : F(L("Klang %d", "sound %d"), world::rain.noiseSfx);
        ch |= m.Int(L("Klang", "Sound"), world::rain.noiseSfx, -1, 127, 1, src.c_str(),
                    L("-1 = automatisch pro Strecke. Sonst die Nummer eines Dauer-Klangs aus audiopts.ini der Strecke (Alpine 2/3 Fluss, 4/5 Staudamm; Tropics 1/2 Wasserfall; Parkland 18/19 Bach, 20/21 Fluss; Mediterranean 64-66 Wellen). Nummern, die die Strecke nicht hat, bleiben stumm.",
                      "-1 = automatic per track. Else the number of a looping sound from the track's audiopts.ini (Alpine 2/3 river, 4/5 dam; Tropics 1/2 waterfall; Parkland 18/19 stream, 20/21 river; Mediterranean 64-66 waves). Numbers the track does not have stay silent."));
        if (rs.loopSfx == -1 && world::rain.noiseSfx < 0) m.Info(L("Hinweis", "Note"), L("Strecke nicht erkannt - Klang von Hand wählen", "track not recognised - pick a sound by hand"));
        ch |= m.Toggle(L("Wind dazu", "Plus wind"), world::rain.noiseWind,
                       L("Zusätzlich die Wind-Schleife des Spiels (Tunnel / Brücken), im Gewitter in Böen.", "Also the game's wind loop (tunnels / bridges), gusting in a storm."));
        if (world::rain.noiseWind)
            ch |= m.Int(L("Wind-Tonhöhe", "Wind pitch"), world::rain.noisePitch, 16, 100, 2, "%d",
                        L("Das Spiel: 64 im Tunnel, 44 bis 84 auf Brücken.", "The game: 64 in tunnels, 44 to 84 on bridges."));
        if (!rs.noiseHooked) m.Info(L("Hinweis", "Note"), L("Hook fehlt (Log)", "hook missing (log)"));
    }
    m.Section(L("ZUSTAND", "STATUS"));
    std::string st = F("%d / %d", rs.live, rs.want);
    if (rs.failed) st += L(" · abgebrochen (Log)", " · stopped (log)");
    else if (!rs.defOk) st += L(" · Wasser-Partikel fehlen", " · water particles missing");
    if (!rs.lodOk) st += L(" · Auto-Partikel sind aus!", " · car particles are off!");
    if (rs.covered) st += L(" · überdacht", " · covered");
    m.Info(L("Tropfen", "Drops"), st.c_str(), L("Tropfen in der Luft / gewollt. Die Effekte des Spiels (Staub, Funken) dürfen Tropfen verdrängen.", "Drops in the air / wanted. The game's own effects (dust, sparks) may push drops out."));
    std::string ps = F(L("%d von %d frei", "%d of %d free"), rs.poolFree, rs.pool);
    m.Info(L("Partikel-Speicher", "Particle pool"), ps.c_str(),
           L("Alle Partikel des Spiels teilen sich diesen Speicher (Original: 450). Der Regen nimmt nur freie Plätze und lässt immer 256 für Staub, Funken und Gischt übrig.",
             "All of the game's particles share this pool (original: 450). The rain only takes free slots and always leaves 256 for dust, sparks and spray."));
    if (rs.pool <= 450) m.Info(L("Hinweis", "Note"), L("Speicher nicht vergrößert (Log)", "pool not enlarged (log)"));
    if (ch) SaveSettings();
}

void SnowPage(Menu& m) {
    m.Title(L("SCHNEE EINSTELLEN", "SNOW SETUP"));
    world::SnowCfg& s = world::snow;
    world::RainState rs = world::RainInfo();
    world::SnowState ss = world::SnowInfo();
    bool ch = false;
    m.Section(L("Flocken", "Flakes"));
    ch |= m.Int(L("Flocken höchstens", "Flakes at most"), s.maxFlakes, 40, 3000, 50, "%d",
                L("Anteil am Partikel-Speicher des Spiels (4096 Plätze für alles).", "Share of the game's particle pool (4096 slots for everything)."));
    ch |= m.Float(L("Blase", "Bubble"), s.radius, 5.0f, 20.0f, 0.5f, "%.1f m", L("Halbe Breite des Kastens um die Kamera, in dem es schneit. Kleiner = dichter.", "Half width of the box around the camera it snows in. Smaller = denser."));
    ch |= m.Float(L("Fallgeschwindigkeit", "Fall speed"), s.speed, 0.4f, 6.0f, 0.1f, "%.1f m/s");
    ch |= m.Float(L("Treiben", "Drift"), s.sway, 0.0f, 3.0f, 0.1f, "%.1f m/s", L("Wie weit die Flocken beim Fallen hin und her treiben.", "How far the flakes drift about while falling."));
    ch |= m.Float(L("Flockengröße", "Flake size"), s.size, 0.005f, 0.1f, 0.002f, "%.3f m");
    ch |= m.Float(L("Deckkraft", "Opacity"), s.opacity, 0.1f, 1.0f, 0.05f, "%.2f");
    ch |= m.Int(L("Bild der Flocke", "Flake image"), s.art, 0, 20, 1, F("particle.fsh %04d", s.art).c_str(),
                L("0019 ist ein ausgefranster weißer Stern, 0003 eine weiche Wolke. Alle Bilder stammen aus dem Spiel.", "0019 is a frayed white star, 0003 a soft cloud. All images come from the game."));
    m.Section(L("Schneedecke", "Snow cover"));
    ch |= m.Float(L("Deckung", "Coverage"), s.cover, 0.1f, 1.0f, 0.05f, "%.2f", L("Wie weiß Wiesen, Erde und Dächer werden.", "How white grass, earth and roofs become."));
    ch |= m.Float(L("Auf der Straße", "On the road"), s.road, 0.0f, 1.0f, 0.05f, "%.2f", L("Anteil davon auf Straßen und Pflaster. 0 = geräumt.", "Share of that on roads and paving. 0 = cleared."));
    ch |= m.Float(L("Bäume und Felsen", "Trees and rock"), s.trees, 0.0f, 1.0f, 0.05f, "%.2f");
    ch |= m.Float(L("Weiß nach", "White after"), s.settle, 0.0f, 300.0f, 5.0f, "%.0f s",
                  L("So lange dauert es, bis alles weiß ist. Ein Rennen, das im Schnee startet, ist sofort weiß. Nach dem Ausschalten taut es in 15 s.", "How long it takes until everything is white. A race that starts in snow is white at once. After switching off it thaws in 15 s."));
    m.Section(L("Räder und Wind", "Wheels and wind"));
    ch |= m.Float(L("Schneefahne", "Snow spray"), s.sprayAmt, 0.0f, 2.0f, 0.1f, "%.1f", L("Wie viel Schnee die Räder aufwirbeln.", "How much snow the wheels throw up."));
    ch |= m.Toggle(L("Windgeräusch", "Wind noise"), s.noise, L("Die Wind-Schleife des Spiels, leise und in Böen.", "The game's wind loop, quietly and in gusts."));
    m.Section(L("Zustand", "Status"));
    m.Info(L("Flocken", "Flakes"), F("%d / %d%s", rs.snow ? rs.live : 0, rs.snow ? rs.want : 0, rs.failed ? L(" · abgebrochen (Log)", " · stopped (log)") : "").c_str());
    m.Info(L("Schneedecke", "Snow cover"), F("%.0f %% · %d / %d", ss.cover * 100.0f, ss.white, ss.textures).c_str(), L("Wie weit es zugeschneit ist, dazu weiße / bekannte Texturen der Strecke.", "How far it has snowed in, plus white / known textures of the track."));
    m.Info(L("Strecke", "Track"), ss.groundFailed ? L("abgebrochen (Log)", "stopped (log)") : ss.area ? ss.area : L("nicht erkannt", "not recognised"));
    m.Info("emitter_snow", ss.emitter ? L("geladen", "loaded") : L("nicht geladen", "not loaded"),
           L("Die Schnee-Partikel der Entwickler: fertig in den Dateien, aber nie eingebunden. Ohne sie nehmen die Räder die Wasser-Gischt.", "The developers' snow particles: finished in the files but never hooked up. Without them the wheels use the water spray."));
    if (ch) SaveSettings();
}

void WeatherPage(Menu& m) {
    const bool de = S.lang == 1;
    m.Title(L("WETTER & TAGESZEIT", "WEATHER & TIME OF DAY"));
    if (!game::Ok()) return;
    unsigned hooks = world::Installed();
    static int preset = 0;
    const char* presets[world::PRESET_COUNT];
    for (int i = 0; i < world::PRESET_COUNT; ++i) presets[i] = world::PresetName(i, de);
    if (m.List(L("Stimmung", "Mood"), preset, presets, world::PRESET_COUNT,
               L("Fertige Mischungen aus Nebel, Licht und Scheinwerfern - nur mit den Mitteln des Spiels. In den Unterpunkten kannst du nachjustieren.",
                 "Ready-made mixes of fog, light and headlights - using only the game's own systems. Fine-tune them below.")))
        world::ApplyPreset(preset);

    m.Section(L("TAGESZEIT", "Time of day"));
    m.Toggle(L("Tageszeit-Lauf", "Day cycle"), world::day.on,
             L("Eine Uhr fährt Licht und Nebel durch den Tag, die Sonne wandert und die Auto-Schatten drehen mit. Auch die Strecke wird abends rot und nachts dunkel. Solange die Uhr an ist, ruhen Stimmung, Nebel und Licht.",
                 "A clock drives light and fog through the day, the sun moves and the car shadows turn with it. The track itself turns red in the evening and dark at night too. While the clock is on, mood, fog and light settings rest."));
    if (world::day.on) {
        int hh = (int)world::day.hour, mm = (int)((world::day.hour - hh) * 60.0f);
        m.Info(L("  Jetzt", "  Now"), F("%02d:%02d · %s", hh, mm, world::DayPhase(de)).c_str());
        m.Toggle(L("  Uhr läuft", "  Clock runs"), world::day.run, L("Aus = die Uhrzeit bleibt stehen (z. B. für Screenshots im Abendrot).", "Off = the time stands still (e.g. for screenshots at sunset)."));
        m.Float(L("  Uhrzeit", "  Time"), world::day.hour, 0.0f, 23.75f, 0.25f, "%.2f h", L("0 = Mitternacht, 12.5 = das Licht der Strecke, 19 = Sonnenuntergang.", "0 = midnight, 12.5 = the track's own light, 19 = sunset."));
        m.Float(L("  Ein Tag dauert", "  A day lasts"), world::day.minutes, 1.0f, 120.0f, 1.0f, "%.0f min",
                L("Spielzeit: Pause hält die Uhr an, Zeitlupe verlangsamt sie.", "Game time: pausing stops the clock, slow motion slows it down."));
        m.Toggle(L("  Scheinwerfer automatisch", "  Automatic headlights"), world::day.autoLights,
                 L("Alle Scheinwerfer an von der Dämmerung bis zum Morgen und im Gewitter - nur wenn du sie nicht selbst eingestellt hast.", "All headlights on from dusk to dawn and in a storm - only if you have not set them yourself."));
    }
    m.Section(L("STRECKENLICHT", "TRACK LIGHT"));
    {
        bool ch = m.Toggle(L("Strecke folgt Uhrzeit und Wetter", "Track follows time and weather"), world::trackLight.on,
                           L("Sonne und Schatten sind fest in die Farben der Strecke gemalt. Das Menü rechnet diese Farben im Speicher um: nachts dunkel und bläulich, abends warm, bei Regen und Schnee ohne Sonnenflecken. Aus = die Strecke bleibt immer sonnig.",
                             "Sun and shade are painted into the colours of the track. The menu changes these colours in memory: dark and bluish at night, warm in the evening, no sunny patches in rain and snow. Off = the track always stays sunny."));
        if (world::trackLight.on)
            ch |= Percent(m, L("  Wie stark", "  How much"), world::trackLight.amount, 150, L("100 % ist abgestimmt. Weniger = die Nacht bleibt heller, mehr = dunkler.", "100 % is the tuned look. Less = the night stays brighter, more = darker."));
        if (ch) SaveSettings();
    }
    m.Section(L("REGEN", "RAIN"));
    m.Toggle(L("Regen", "Rain"), world::rain.on,
             L("Regen aus den Partikeln des Spiels rund um die Kamera, auch in Freecam und Kino-Kamera. In Tunneln bleibt es trocken. Blendet über 4 s ein und aus.",
                 "Rain from the game's own particles around the camera, also in the freecam and the cinema camera. Tunnels stay dry. Fades in and out over 4 s."));
    world::RainState rs = world::RainInfo();
    if (world::rain.on || (world::storm.on && world::storm.rain) || rs.live > 0) {
        bool ch = false;
        ch |= m.Float(L("  Stärke", "  Amount"), world::rain.amount, 0.05f, 1.0f, 0.05f, "%.2f");
        ch |= m.Float(L("  Wind", "  Wind"), world::rain.wind, 0.0f, 20.0f, 0.5f, "%.1f m/s", L("Schräger Regen. Ein Gewitter legt 3 m/s drauf.", "Slanted rain. A storm adds 3 m/s."));
        if (world::rain.wind > 0.0f || world::storm.on) ch |= m.Float(L("  Windrichtung", "  Wind direction"), world::rain.windDir, 0.0f, 359.0f, 15.0f, "%.0f°");
        ch |= m.Toggle(L("  Tropfen auf der Kamera", "  Drops on the camera"), world::rain.lens,
                       L("Die Wasser-Spritzer des Spiels auf dem Bild: Tropfen, die direkt hinter der Kamera durchfallen, bleiben kurz auf der Linse. Wer durch den Regen fährt, sammelt mehr ein. Nicht in Tunneln. Braucht volle Auto-Partikel.",
                         "The game's own water splatters on the picture: drops falling right behind the camera stick to the lens for a moment. Driving through the rain collects more. Not in tunnels. Needs full car particles."));
        ch |= m.Toggle(L("  Grauer Himmel", "  Grey sky"), world::rain.grey, L("Mit dem Regen wird das Licht grauer und dunkler und der Nebel dichter (etwas weniger als im Gewitter).", "With the rain the light gets greyer and darker and the fog thicker (a little less than in a storm)."));
        // wet road: the game's own wet-road surface (kSurface_WetPaved)
        ch |= m.Toggle(L("  Reifen-Gischt", "  Tyre spray"), world::rain.spray,
                       L("Das Spiel hat einen eigenen Belag \"nasser Asphalt\" (wie Wasser: Gischt hinter jedem Rad ab 8 km/h). Bei Regen leihen sich Asphalt, Beton, Holz, Pflaster und Metall seine Gischt - für alle Autos. Im Gewitter stärker, in Tunneln trocken.",
                         "The game has its own \"wet road\" surface (like water: spray behind every wheel from 8 km/h). In the rain asphalt, concrete, wood, cobbles and metal borrow its spray - for all cars. Stronger in a storm, dry in tunnels."));
        ch |= Percent(m, L("  Nässe: weniger Haftung", "  Wet: less grip"), world::rain.wetGrip, 60,
                      L("So viel Haftung verlieren deine Reifen auf nasser Straße, bei jedem Tempo: in Kurven, beim Gasgeben und beim Bremsen. Gewitter: 1,4-mal so viel. Neben der Straße und für KI-Autos die Hälfte.",
                        "How much grip your tyres lose on a wet road, at any speed: in corners, when accelerating and when braking. Thunderstorm: 1.4 times as much. Off the road and for AI cars half of it."));
        if (rs.grip < 0.0f) m.Info(L("    ", "    "), L("Haftung nicht verfügbar (Log)", "grip not available (log)"));
        if (rs.surfOk < 0) m.Info(L("    ", "    "), L("Belag-Tabelle unerwartet - aus (Log)", "surface table unexpected - off (log)"));
        ch |= m.Toggle(L("  Regenrauschen", "  Rain noise"), world::rain.noise,
                       L("Einen Regen-Ton hat das Spiel nicht. Das Rauschen ist ein Wasser-Klang der Strecke selbst (Alpine: Staudamm, Tropics: Wasserfall, Parkland: Fluss, Mediterranean: Wellen), als Klang-Punkt direkt über der Kamera - überall hörbar, solange es regnet.",
                         "The game has no rain sound. The noise is one of the track's own water sounds (Alpine: dam, Tropics: waterfall, Parkland: river, Mediterranean: waves), as a sound point right above the camera - heard everywhere while it rains."));
        if (ch) SaveSettings();
        m.Sub(L("Regen fein einstellen", "Fine-tune the rain"), RainPage, L("Aussehen der Tropfen, Spritzer auf der Linse, Gischt und Klang.", "Look of the drops, splashes on the lens, spray and sound."));
    }

    m.Section(L("Schnee", "Snow"));
    m.Toggle(L("Schnee", "Snow"), world::snow.on,
             L("Schneefall, weiße Landschaft und glatte Straße. Ersetzt den Regen; mit Gewitter wird es ein Schneesturm. Das Spiel hat dafür einen fertigen Belag und fertige Partikel, die nie benutzt wurden.",
               "Falling snow, a white landscape and a slippery road. Replaces the rain; with a thunderstorm it becomes a blizzard. The game has a finished surface and finished particles for it that were never used."));
    if (world::snow.on) {
        world::SnowCfg& s = world::snow;
        bool ch = false;
        ch |= m.Float(L("  Stärke", "  Amount"), s.amount, 0.05f, 1.0f, 0.05f, "%.2f");
        ch |= m.Float(L("  Wind", "  Wind"), s.wind, 0.0f, 20.0f, 0.5f, "%.1f m/s", L("Ein Gewitter legt 9 m/s drauf.", "A storm adds 9 m/s."));
        if (s.wind > 0.0f || world::storm.on) ch |= m.Float(L("  Windrichtung", "  Wind direction"), s.windDir, 0.0f, 359.0f, 15.0f, "%.0f°");
        ch |= m.Toggle(L("  Schnee bleibt liegen", "  Snow settles"), s.ground,
                       L("Schneetexturen hat das Spiel nicht. Das Menü färbt die Texturen der Strecke im Speicher weiß und nimmt ihrem gemalten Licht die Farbe: Wiesen, Erde, Dächer, Felsen, Bäume und etwas Straße. Die Spieldateien bleiben unberührt.",
                         "The game has no snow textures. The menu turns the track's own textures white in memory and takes the colour out of its painted light: grass, earth, roofs, rock, trees and some of the road. The game files are not touched."));
        ch |= Percent(m, L("  Glätte: weniger Haftung", "  Slippery: less grip"), s.slip, 60,
                      L("So viel Haftung verlieren deine Reifen auf Schnee, bei jedem Tempo: in Kurven, beim Gasgeben und beim Bremsen. Ab etwa 30 % wird es richtig rutschig. KI-Autos verlieren die Hälfte.",
                        "How much grip your tyres lose on snow, at any speed: in corners, when accelerating and when braking. From about 30 % on it gets really slippery. AI cars lose half of it."));
        ch |= m.Toggle(L("  Schneefahne an den Rädern", "  Snow behind the wheels"), s.spray);
        ch |= m.Toggle(L("  Heller, grauer Himmel", "  Bright grey sky"), s.grey);
        if (ch) SaveSettings();
        m.Sub(L("Schnee fein einstellen", "Fine-tune the snow"), SnowPage, L("Flocken, Schneedecke, Räder und Wind.", "Flakes, snow cover, wheels and wind."));
    }

    m.Section(L("GEWITTER", "THUNDERSTORM"));
    m.Toggle(L("Gewitter", "Thunderstorm"), world::storm.on,
             L("Dunkel, grau, dichter Nebel - und in Abständen zucken Blitze: ein kurzer Lichtstoß auf alle Autos und ein greller, blauweißer Nebel über die ganze Szene (Strecke und Himmel), oft mit Nachblitz. Bringt den Regen mit (abschaltbar). Blendet über 3 s ein und aus.",
               "Dark, grey, thick fog - and every now and then lightning strikes: a short burst of light on all cars and a bright, blue-white fog over the whole scene (track and sky), often with a second strike. Brings the rain along (can be switched off). Fades in and out over 3 s."));
    if (world::storm.on) {
        m.Float(L("  Blitze etwa alle", "  Lightning about every"), world::storm.every, 2.0f, 60.0f, 1.0f, "%.0f s");
        m.Float(L("  Verdunkeln", "  Darken"), world::storm.dark, 0.0f, 1.0f, 0.1f, "x%.1f", L("0 = nur Blitze, 1 = richtig düster.", "0 = lightning only, 1 = really gloomy."));
        if (m.Toggle(L("  mit Regen", "  With rain"), world::storm.rain, L("Das Gewitter bringt den Regen mit, so wie er oben eingestellt ist.", "The storm brings the rain along, as set up above.")))
            SaveSettings();
    }
    if (m.Action(L("Blitz jetzt", "Lightning now"), L("Ein einzelner Blitz, auch ohne Gewitter - gut für Trailer-Bilder.", "A single strike, also without a storm - nice for trailer shots.")))
        world::Lightning();

    if (hooks & 1) {
        m.Section(L("NEBEL", "FOG"));
        if (m.Toggle(L("Nebel anpassen", "Custom fog"), world::fog.on,
                     L("Überschreibt den Nebel der Strecke direkt bevor das Spiel ihn an die Grafik gibt. Startet mit den Werten der Strecke. Wirkt auch bei niedriger Grafikqualität, wo das Spiel den Nebel sonst abschaltet.",
                       "Overrides the track's fog right before the game hands it to the renderer. Starts from the track's values. Also works at low graphics quality, where the game otherwise switches fog off.")) &&
            world::fog.on)
            world::SeedFog();
        if (world::fog.on) {
            m.Toggle(L("Nebel an", "Fog on"), world::fog.enabled);
            m.Float(L("Dichte", "Density"), world::fog.density, 0.0f, 4.0f, 0.02f, "%.2f",
                    L("Wie dicht der Nebel ist. Die Strecken nutzen 0.08 bis 1.0. Ab etwa 1.5 wird es Nebelsuppe.",
                      "How thick the fog is. The tracks use 0.08 to 1.0. From about 1.5 on it gets really thick."));
            m.Float(L("Himmel-Nebel", "Sky fog"), world::fog.sky, 0.0f, 0.5f, 0.005f, "%.3f",
                    L("Wie stark der Himmel im Nebel verschwindet (Faktor auf die Dichte). Die Strecken nutzen 0 bis 0.03 - höher färbt den Himmel in die Nebelfarbe.",
                      "How much the sky disappears in the fog (factor on the density). The tracks use 0 to 0.03 - higher paints the sky in the fog colour."));
            m.Int(L("Rot", "Red"), world::fog.r, 0, 255, 5, "%d");
            m.Int(L("Grün", "Green"), world::fog.g, 0, 255, 5, "%d");
            m.Int(L("Blau", "Blue"), world::fog.b, 0, 255, 5, "%d");
        }
        int rgb[3];
        float d, sk;
        bool q;
        if (world::TrackFog(rgb, d, sk, q))
            m.Info(L("Nebel der Strecke", "Track fog"), F(L("RGB %d/%d/%d · Dichte %.2f · Himmel %.3f%s", "RGB %d/%d/%d · density %.2f · sky %.3f%s"),
                                                        rgb[0], rgb[1], rgb[2], d, sk, q ? "" : L(" · aus (Grafikqualität)", " · off (graphics quality)")).c_str(),
                   L("Kommt aus drvpath.ini und wechselt zwischen den Streckenabschnitten.", "Comes from drvpath.ini and changes between track sections."));
    }

    m.Section(L("LICHT & SONNE", "LIGHT & SUN"));
    if (m.Toggle(L("Licht anpassen", "Custom light"), world::light.on,
                 L("Umgebungslicht, Sonnenfarbe und Sonnenrichtung für Autos und ihre Schatten, dazu Helligkeit und Farbe der Strecke.",
                   "Ambient light, sun colour and sun direction for the cars and their shadows, plus brightness and colour of the track.")) &&
        world::light.on)
        world::SeedLight();
    if (world::light.on) {
        const char* tints[world::TINT_COUNT];
        for (int i = 0; i < world::TINT_COUNT; ++i) tints[i] = world::TintName(i, de);
        m.Float(L("Strecke", "Track"), world::light.track, 0.1f, 1.5f, 0.05f, "x%.2f", L("Helligkeit der Strecke selbst.", "Brightness of the track itself."));
        m.List(L("Farbe Strecke", "Track colour"), world::light.trackTint, tints, world::TINT_COUNT);
        m.Float(L("Umgebungslicht", "Ambient light"), world::light.ambient, 0.0f, 2.0f, 0.05f, "x%.2f");
        m.List(L("Farbe Umgebung", "Ambient colour"), world::light.ambientTint, tints, world::TINT_COUNT);
        m.Float(L("Sonnenlicht", "Sunlight"), world::light.sun, 0.0f, 2.0f, 0.05f, "x%.2f");
        m.List(L("Farbe Sonne", "Sun colour"), world::light.sunTint, tints, world::TINT_COUNT);
        m.Float(L("Sonne Richtung", "Sun direction"), world::light.azimuth, 0.0f, 355.0f, 5.0f, "%.0f°",
                L("Himmelsrichtung der Sonne. Die Schatten der Autos drehen mit.", "Compass direction of the sun. The cars' shadows turn with it."));
        m.Float(L("Sonne Höhe", "Sun height"), world::light.elevation, 2.0f, 89.0f, 1.0f, "%.0f°",
                L("Tief stehende Sonne = lange Schatten.", "Low sun = long shadows."));
    }
}

void GraphicsPage(Menu& m) {
    const bool de = S.lang == 1;
    m.Title(L("GRAFIK & EFFEKTE", "GRAPHICS & EFFECTS"));
    unsigned hooks = world::Installed();
    if (!game::Ok()) return;
    m.Section(L("AUTOS", "CARS"));
    if (hooks & 64) {
        static const char* const kLodDe[] = {"wie im Spiel", "doppelte Entfernung", "vierfache Entfernung", "immer volle Details"};
        static const char* const kLodEn[] = {"as in the game", "double distance", "four times the distance", "always full detail"};
        uintptr_t lc = game::PlayerCar() ? WatchedCar() : 0;
        float det = lc ? world::CarDetail(lc) : -1.0f;
        m.List(L("Auto-Details (LOD)", "Car detail (LOD)"), world::vis.carLod, de ? kLodDe : kLodEn, 4,
               (std::string(L("Das Spiel vereinfacht Autos schon nach wenigen Metern: Detailstufe = 100 minus 1 pro Meter Abstand zur Kamera. Zuerst verschwindet der Fahrer, dann kommen gröbere Karosserien, am Ende ein Klotz ohne Fenster und Räder. Hier rechnet das Spiel mit einem kürzeren Abstand, seine eigenen Modelle und Schwellen bleiben. Kostet auf heutigen PCs nichts. Dein Auto gerade: ",
                              "The game simplifies cars after only a few metres: detail = 100 minus 1 per metre to the camera. First the driver disappears, then coarser bodies follow, finally a block without windows and wheels. Here the game measures a shorter distance; its own models and thresholds stay. Costs nothing on today's PCs. Your car right now: ")) +
                (det >= 0.0f ? F("%.0f/100", det) : std::string("-")) + ".").c_str());
        m.Toggle(L("Zoom berücksichtigen", "Account for zoom"), world::vis.carLodZoom,
                 L("Mit Teleobjektiv (Kino-Kamera, Freecam-Zoom) ist ein Auto groß im Bild, obwohl es weit weg ist: dann zählt die Bildgröße statt der Entfernung.",
                   "With a long lens (cinema camera, freecam zoom) a car is big in the picture although it is far away: then the picture size counts instead of the distance."));
    }

    if (hooks & 8) {
        m.Toggle(L("Dein Auto unsichtbar", "Your car invisible"), world::vis.hidePlayer,
                 L("Das Spiel überspringt Modell, Schatten und Lichter deines Autos. Physik und Kollision bleiben - gut für Aufnahmen mit Autopilot und Freecam. Qualm und Bremsspuren entstehen weiter.",
                   "The game skips your car's model, shadow and lights. Physics and collision stay - good for shots with autopilot and freecam. Smoke and skid marks still appear."));
        m.Toggle(L("Andere Autos unsichtbar", "Other cars invisible"), world::vis.hideOthers,
                 L("Blendet alle anderen Autos aus. Sie fahren und kollidieren weiter.", "Hides all other cars. They keep driving and colliding."));
    }
    static const char* const kShadowDe[] = {"wie im Spiel", "aus", "nur Bodenfleck"};
    static const char* const kShadowEn[] = {"as in the game", "off", "ground splat only"};
    m.List(L("Schatten", "Shadows"), world::vis.shadows, de ? kShadowDe : kShadowEn, 3);
    if (m.Float(L("Schattenlänge begrenzen", "Limit shadow length"), world::shadowMinSun, 1.0f, 60.0f, 1.0f, "%.0f°",
                L("Bei tief stehender Sonne werden die Auto-Schatten endlos lang und laufen über die ganze Karte. Für die Schatten steht die Sonne deshalb nie tiefer als dieser Wert, das Licht auf den Autos bleibt gleich. 15° = lang, aber heil.",
                 "With a low sun the car shadows grow endlessly long and run across the whole map. So for the shadows the sun never stands lower than this value, the light on the cars stays the same. 15° = long but intact.")))
        SaveSettings();

    m.Toggle(L("Spiegelungen einfrieren", "Freeze reflections"), world::vis.freezeReflections,
             L("Überspringt die Aktualisierung der Umgebungs-Spiegelung: Der Lack zeigt das letzte Bild weiter, statt die Umgebung mitzunehmen. Wirkt nur, wenn die Grafikoption dynamische Spiegelungen nutzt.",
               "Skips the update of the environment reflection: the paint keeps showing the last picture instead of the passing world. Only matters when the graphics option uses dynamic reflections."));
    m.Section(L("HIMMEL & STRECKE", "SKY & TRACK"));
    m.Toggle(L("Himmel", "Sky"), world::vis.sky,
             L("Aus = das Spiel zeichnet die Himmelskuppel nicht. Dahinter liegt die Hintergrundfarbe (siehe unten).",
               "Off = the game skips the sky dome. Behind it is the background colour (see below)."));
    static const char* const kBgDe[] = {"wie im Spiel (Oliv)", "Nebelfarbe", "Schwarz"};
    static const char* const kBgEn[] = {"as in the game (olive)", "fog colour", "black"};
    m.List(L("Hintergrundfarbe", "Background colour"), world::vis.background, de ? kBgDe : kBgEn, 3,
           L("Die Farbe, mit der das Spiel das Bild löscht - fest im Code als Oliv. Sichtbar bei „Himmel aus“. Nebelfarbe = nahtlose Nebelwand, Schwarz = Nachthimmel.",
             "The colour the game clears the picture with - hard-coded olive. Visible with the sky off. Fog colour = seamless wall of fog, black = night sky."));
    static const char* const kSunDe[] = {"wie im Spiel", "an", "aus"};
    static const char* const kSunEn[] = {"as in the game", "on", "off"};
    m.List(L("Sonne am Himmel", "Sun in the sky"), world::vis.sunSprite, de ? kSunDe : kSunEn, 3,
           L("Der LOD-Schalter sun.doRender - das Spiel zeichnet die Sonne nur auf der höchsten Grafikstufe.", "The LOD switch sun.doRender - the game only draws the sun at the highest graphics level."));
    if (hooks & 128) {
        uintptr_t sun = 0;
        bool has = world::SunInfo(&sun);
        m.Toggle(L("Sonnen-Glow wecken (Versuch)", "Wake the sun glow (experiment)"), world::vis.sunGlow,
                 has ? L("Toter Code: Das Spiel lädt eine Sonne ([SunGlow] in lighting.ini, sun.fsh) und hat eine echte Zeichenfunktion dafür - aufgerufen wird sie nie, der Weg endet in einem leeren Rücksprung. Das Menü ruft sie nach dem Streckendurchgang selbst auf. Ob und wo etwas erscheint, ist offen - Rückmeldung bitte mit Screenshot.",
                       "Dead code: the game loads a sun ([SunGlow] in lighting.ini, sun.fsh) and has a real draw routine for it - it is never called, the path ends in an empty return. The menu calls it itself after the track pass. Whether and where something shows up is open - feedback with a screenshot, please.")
                     : L("Diese Strecke hat kein Sonnen-Objekt.", "This track has no sun object."));
    }
    if (hooks & 32)
        m.Toggle(L("Streckenlichter", "Track lights"), world::vis.trackGlows,
                 L("Die Leucht-Punkte der Strecke (Laternen, Lampen aus lightglow.dat). Nicht jede Strecke hat welche - z. B. Alpine Abschnitt 2, Mediterranean 5/11, Parkland 6/15/20.",
                   "The track's light glows (street lamps, lamps from lightglow.dat). Not every track has them - e.g. Alpine section 2, Mediterranean 5/11, Parkland 6/15/20."));
    m.Float(L("Größe Streckenlichter", "Track light size"), world::vis.glowSize, 0.25f, 6.0f, 0.25f, "x%.2f",
            L("Macht die Laternen größer, z. B. für die Stimmung „Nacht“. Das Spiel rechnet Größe = Abstand / GlowScale + GlowDistScale - beide Werte werden skaliert.",
              "Makes the street lamps bigger, e.g. for the night mood. The game computes size = distance / GlowScale + GlowDistScale - both are scaled."));
    {
        float gf = world::GameFar();
        m.Float(L("Sichtweite", "View distance"), world::vis.viewDist, 0.5f, 4.0f, 0.25f, "x%.2f",
                (std::string(L("Hintere Clip-Ebene aller Kameras. Weiter sieht man nur, was geladen ist: das Spiel hält drei Streckenabschnitte und zeichnet Autos bis ca. 300 m. Wirkt vor allem auf langen Geraden und mit der Freecam. Wert des Spiels: ",
                               "Far clipping plane of every camera. You only see further what is loaded: the game keeps three track sections and draws cars up to about 300 m. Mostly visible on long straights and with the freecam. The game's value: ")) +
                 (gf > 0.0f ? F("%.0f m", gf) : std::string("-")) + ".").c_str());
    }
    m.Section(L("BREMSSPUREN", "SKID MARKS"));
    m.Toggle(L("Neue Bremsspuren", "New skid marks"), world::vis.skidGenerate);
    m.Toggle(L("Bremsspuren anzeigen", "Show skid marks"), world::vis.skidDraw,
             L("Blendet alle Bremsspuren aus, ohne sie zu löschen - wieder an, und sie sind zurück.", "Hides all skid marks without deleting them - switch back on and they return."));
    if (m.Action(L("Bremsspuren löschen", "Delete skid marks"),
                 L("Entfernt alle Bremsspuren der Strecke mit der Löschfunktion des Spiels - für saubere Aufnahmen. Lässt sich nicht rückgängig machen.",
                   "Removes every skid mark on the track with the game's own delete function - for clean shots. Cannot be undone.")))
        world::ClearSkids(), m.Notify(L("Bremsspuren gelöscht", "Skid marks deleted"));
    m.Section(L("PARTIKEL", "PARTICLES"), L("Qualm, Funken und Staub der Autos und die Effekte der Strecke: Wasserfälle, Lagerfeuer, Lava, Geysire, Laub.",
                                             "The cars' smoke, sparks and dust and the track's own effects: waterfalls, camp fires, lava, geysers, leaves."));
    m.Toggle(L("Auto-Partikel", "Car particles"), world::vis.carParticles,
             L("Qualm, Funken, Staub und Gras von den Autos (LOD-Schalter des Spiels).", "Smoke, sparks, dust and grass from the cars (the game's LOD switches)."));
    m.Toggle(L("Welt-Partikel", "World particles"), world::vis.worldParticles,
             L("Effekte der Strecke (der Startschalter -noparticles). Vorhandene verschwinden erst nach und nach.", "Track effects (the -noparticles start switch). Existing ones fade out over time."));
    m.Float(L("Welt: Dichte", "World: density"), world::vis.wpDensity, 0.25f, 4.0f, 0.25f, "x%.2f",
            L("Wie oft die Effekte neue Partikel ausstoßen. Hohe Werte füllen den Partikel-Speicher des Spiels - dann bleiben einzelne Effekte leer.",
              "How often the effects emit new particles. High values fill the game's particle pool - some effects then stay empty."));
    m.Float(L("Welt: Größe", "World: size"), world::vis.wpSize, 0.25f, 4.0f, 0.25f, "x%.2f", L("Gilt für neue Partikel.", "Applies to new particles."));
    m.Float(L("Welt: Lebensdauer", "World: lifetime"), world::vis.wpLife, 0.25f, 4.0f, 0.25f, "x%.2f", L("Gilt für neue Partikel.", "Applies to new particles."));
    m.Float(L("Welt: Reichweite", "World: range"), world::vis.wpRange, 0.5f, 4.0f, 0.25f, "x%.2f",
            L("Ab welcher Entfernung die Effekte ein- und ausgeblendet werden (Spiel: ca. 300-325 m).", "The distance at which the effects fade in and out (game: about 300-325 m)."));

    m.Section(L("Effekt auslösen", "Trigger an effect"));
    {
        const char* names[world::FX_EMITTERS];
        for (int i = 0; i < world::FX_EMITTERS; ++i) names[i] = world::EmitterName(i + 1, de);
        int idx = world::fx.emitter - 1;
        if (m.List(L("Effekt", "Effect"), idx, names, world::FX_EMITTERS,
                   L("Die Partikel-Emitter des Spiels (Particle\\carfx.ini) - dieselben, die bei Kontakt, Crash und Untergrund entstehen.",
                     "The game's particle emitters (Particle\\carfx.ini) - the same ones that appear on contact, crashes and surfaces.")))
            world::fx.emitter = idx + 1;
        bool loaded = world::EmitterLoaded(world::fx.emitter);
        m.Info(L("Im Rennen geladen", "Loaded in this race"), loaded ? L("ja", "yes") : L("nein", "no"),
               L("Nur Emitter mit geladener Grafik lassen sich auslösen. Welche geladen sind, entscheidet das Spiel beim Rennstart.",
                 "Only emitters with loaded art can be spawned. The game decides which ones are loaded at race start."));
        static const char* const kTgtDe[] = {"dein Auto", "alle anderen Autos", "alle Autos"};
        static const char* const kTgtEn[] = {"your car", "all other cars", "all cars"};
        m.List(L("An", "On"), world::fx.target, de ? kTgtDe : kTgtEn, world::FX_TARGET_COUNT);
        static const char* const kSpotDe[] = {"Motorhaube", "Heck", "Dach", "Mitte unten"};
        static const char* const kSpotEn[] = {"Bonnet", "Rear", "Roof", "Centre, low"};
        m.List(L("Stelle", "Spot"), world::fx.spot, de ? kSpotDe : kSpotEn, world::FX_SPOT_COUNT);
        m.Float(L("Größe", "Size"), world::fx.size, 0.1f, 3.0f, 0.1f, "x%.1f");
        m.Int(L("Menge pro Auslösung", "Amount per trigger"), world::fx.burst, 1, 80, 1, "%d",
              L("Der Partikel-Speicher fasst 4096 Teilchen für alle Autos zusammen (im Original 450).", "The particle pool holds 4096 particles for all cars together (450 originally)."));
        if (m.Action(L("Auslösen", "Trigger"))) {
            if (loaded) world::FxTrigger();
            else m.Notify(L("%s ist in diesem Rennen nicht geladen", "%s is not loaded in this race"), world::EmitterName(world::fx.emitter, de));
        }
        m.Toggle(L("Dauerhaft ausstoßen", "Emit continuously"), world::fx.stream,
                 L("Z. B. Rauch an der Motorhaube = Motorschaden-Look, Feuer am Heck, Funken unter dem Auto.",
                   "E.g. smoke at the bonnet = blown engine look, fire at the rear, sparks under the car."));
        m.Int(L("Abstand (Ticks)", "Interval (ticks)"), world::fx.interval, 1, 30, 1, "%d");
    }

}

void TimePage(Menu& m) {
    const bool de = S.lang == 1;
    m.Title(L("ZEIT & SCHWERKRAFT", "TIME & GRAVITY"));
    m.Toggle(L("Zeitlupe dauerhaft", "Permanent slow motion"), g_slowmo,
             L("Verlangsamt die gesamte Simulation über den Zeitfaktor des Spiels.", "Slows down the whole simulation using the game's time scale."));
    m.Float(L("Zeitfaktor", "Time scale"), g_slowmoFactor, 0.1f, 2.0f, 0.05f, "x%.2f",
            L("1.00 = normal, 0.25 = Bullet-Time, 2.00 = doppelt so schnell.", "1.00 = normal, 0.25 = bullet time, 2.00 = double speed."));
    {
        bool ts = g_timestop;
        if (m.Toggle(L("Zeitstopp (nur du fährst)", "Time stop (only you drive)"), ts,
                     L("Alle anderen Autos bleiben mitten in der Bewegung stehen, du fährst weiter. Beim Ausschalten fahren sie mit ihrem alten Tempo weiter. Der Hubschrauber fliegt weiter. Macht das Replay ab hier ungenau.",
                       "Every other car stops in mid-motion, you keep driving. When switched off they carry on at their old speed. The helicopter keeps flying. Makes the replay inaccurate from here on.")))
            TimestopSet(ts);
    }
    m.Toggle(L("Bullet-Time-Taste", "Bullet time key"), g_bulletTime,
             F(L("Halte %s für Zeitlupe.", "Hold %s for slow motion."), KeyName(S.slowVk).c_str()).c_str());
    m.Float(L("Bullet-Time-Faktor", "Bullet time factor"), g_bulletFactor, 0.05f, 1.0f, 0.05f, "x%.2f");
    m.Section(L("AUTO-ZEITLUPE", "AUTO SLOW MOTION"));
    m.Toggle(L("Auto-Zeitlupe", "Auto slow motion"), g_autoSlow,
             L("Bei einem Crash oder Sprung geht die Zeit kurz in Zeitlupe und blendet dann zurück - wie ein Action-Replay, nur live.",
               "On a crash or a jump time briefly goes into slow motion and then blends back - like an action replay, but live."));
    if (g_autoSlow) {
        m.Toggle(L("  bei Crash", "  on crash"), g_autoSlowCrash,
                 L("Plötzlicher Tempoverlust in Fahrtrichtung: mehr als 60 m/s² (gut 6 g) ab 43 km/h.", "Sudden loss of forward speed: more than 60 m/s² (over 6 g) from 43 km/h."));
        m.Toggle(L("  bei Sprung", "  on jump"), g_autoSlowJump,
                 L("Alle vier Räder länger als 0,2 s ohne Bodenkontakt (Kontakt-Byte jedes Rads).", "All four wheels off the ground for more than 0.2 s (each wheel's contact byte)."));
        m.Float(L("  Zeitfaktor", "  Time scale"), g_autoSlowFactor, 0.05f, 0.9f, 0.05f, "x%.2f");
        m.Float(L("  Dauer", "  Duration"), g_autoSlowSecs, 0.5f, 5.0f, 0.25f, "%.2f s", L("Echtzeit, inklusive Rückblende.", "Real time, including the blend back."));
    }
    m.Section(L("SCHWERKRAFT", "GRAVITY"));
    m.Float(L("Schwerkraft", "Gravity"), g_gravityMul, 0.1f, 3.0f, 0.05f, "x%.2f",
            L("Faktor auf die Erdbeschleunigung der Fahrphysik. Weniger = länger fliegen, aber auch weniger Grip.",
              "Multiplier on the physics gravity. Less = longer flights, but also less grip."));
    if (m.Action(L("Mond-Schwerkraft", "Moon gravity"), L("1.62 m/s² - ein Sechstel der Erde.", "1.62 m/s² - one sixth of Earth."))) g_gravityMul = 0.165f;
    if (m.Action(L("Normale Schwerkraft", "Normal gravity"))) g_gravityMul = 1.0f, g_tilt = 0;
    if (g_tiltHooked) {
        static const char* const kTiltDe[] = {"normal (nach unten)", "nach rechts", "nach links", "nach vorn", "nach hinten", "nach oben", "schwerelos", "schräg rechts"};
        static const char* const kTiltEn[] = {"normal (down)", "to the right", "to the left", "forward", "backward", "upwards", "weightless", "slanted right"};
        m.List(L("Schwerkraft-Richtung", "Gravity direction"), g_tilt, de ? kTiltDe : kTiltEn, 8,
               L("Die Physik des Spiels kennt nur „nach unten“. Das Menü gibt den gewählten Autos nach jedem Physikschritt des Spiels die Differenz zur gewünschten Richtung dazu - rechts, links, vorn und hinten gelten von deinem Auto aus. Räder und Federung rechnen weiter mit „unten“: Die Autos rutschen, kippen und fliegen. Gleiche Stärke wie die Schwerkraft oben.",
                 "The game's physics only knows \"down\". After each physics step of the game the menu gives the chosen cars the difference to the wanted direction - right, left, forward and backward as seen from your car. Wheels and suspension still think \"down\": the cars slide, tip over and fly. Same strength as the gravity above."));
        if (g_tilt) {
            static const char* const kWhoDe[] = {"alle Autos", "nur du", "alle außer dir"};
            static const char* const kWhoEn[] = {"all cars", "only you", "everyone but you"};
            m.List(L("  gilt für", "  applies to"), g_tiltWho, de ? kWhoDe : kWhoEn, 3);
        }
    }
}

// All 77 command line switches of the game (flag table 0x83A5C0, values 0x83A6F4 + id*0x18), classified by who reads
// them (_RE\args_trace.md: every read of every flag in the decompile). Live = read while playing, so a toggle works at
// once; next = read when a race or a car is built; start = read once at startup (shown only); dead = no reader at all.
enum DevClass { DEV_LIVE, DEV_NEXT, DEV_START, DEV_DEAD };
struct DevFlag { int id; int cls; const char* name; const char* de; const char* en; };
const DevFlag kDevFlags[] = {
    {0x0A, DEV_LIVE, "ghost", "Keine Kollision zwischen Autos (Prüfung in 0x4D3EC0 und 0x4D5340). Wände bleiben fest.", "No collision between cars (checked in 0x4D3EC0 and 0x4D5340). Walls stay solid."},
    {0x37, DEV_LIVE, "opentree", "Karriere: Auch gesperrte Events lassen sich starten - der Event-Dialog (TreeEventDlg 0x498240) überspringt seine Sperr-Meldung. Das Profil bleibt unverändert.", "Career: locked events can be started too - the event dialog (TreeEventDlg 0x498240) skips its lock message. The profile stays unchanged."},
    {0x07, DEV_LIVE, "nomovie", "Movie::Play 0x4D79D0 spielt keine Filme mehr (Intro, Leerlauf-Film, Zwischenfilme).", "Movie::Play 0x4D79D0 plays no movies any more (intro, idle movie, cut movies)."},
    {0x06, DEV_LIVE, "nomusic", "Der Musik-Player startet keine neuen Titel mehr (11 Abfragen im Player 0x5130E0-0x514D90).", "The music player starts no new tracks (11 checks in the player 0x5130E0-0x514D90)."},
    {0x20, DEV_LIVE, "nofrustration", "Entwickler-Komfort: überspringt einige Meldungen und Rückfragen und das Titelbild, Musik blendet sofort um (6 Stellen). Vorsicht: Rückfragen entfallen.", "Developer convenience: skips some messages and confirmations and the title screen, music cross-fades at once (6 places). Careful: confirmations are gone."},
    {0x28, DEV_LIVE, "noparticles", "Keine Welt-Partikel (Gischt, Feuer, Lava der Strecke; 0x4A3C00). Auch unter Welt & Zeit → Sichtbarkeit.", "No world particles (spray, fires, lava of the track; 0x4A3C00). Also under World & Time → Visibility."},
    {0x47, DEV_LIVE, "helicoptersOnly", "Die Polizei schickt nur Hubschrauber (Verstärkungs-Logik 0x4AB230, 0x4AB3B0, 0x4AB520).", "The police only send helicopters (backup logic 0x4AB230, 0x4AB3B0, 0x4AB520)."},
    {0x39, DEV_LIVE, "damage", "Eine Schadens-Testfunktion (0x42DAA0) trifft zehnfach. Wer sie aufruft, ist noch offen.", "A damage test function (0x42DAA0) hits ten times. Who calls it is still open."},
    {0x25, DEV_LIVE, "screenshots", "Spieleigene Screenshot-Taste P: speichert testimage_0000.tga im Spielordner (0x5437A0). Versuch - beim Start richtet der Schalter noch etwas am Grafikgerät ein (0x4D6270).", "The game's own screenshot key P: saves testimage_0000.tga to the game folder (0x5437A0). Experiment - at startup the switch also sets something up on the graphics device (0x4D6270)."},
    {0x44, DEV_NEXT, "maxdamage", "Autos starten voll beschädigt: der Aufbau des Schadensmodells (0x42D390) und die Reparatur (0x42D630) setzen jede Zone auf Maximum. Ab dem nächsten Auto bzw. der nächsten Reparatur.", "Cars start fully damaged: building the damage model (0x42D390) and repairing (0x42D630) set every zone to maximum. From the next car or repair on."},
    {0x2F, DEV_NEXT, "aicopswin", "Entkommen zählt als Festnahme (setzt beim Aufbau der KI 0x70305C; im Menü unter Polizei als „Cops gewinnen“ live).", "Escaping counts as busted (sets 0x70305C when the AI is built; live in the menu under Police as \"Cops win\")."},
    {0x3A, DEV_NEXT, "traffic", "Verkehr erzwingen: Der Rennaufbau (0x4FBD90) stellt die Verkehrs-Option auf 3.", "Force traffic: the race setup (0x4FBD90) sets the traffic option to 3."},
    {0x0D, DEV_NEXT, "hp", "Der Auto-Lader (0x422BD0) lädt jedes Auto als Hot-Pursuit-Variante. Wirkung ungeprüft.", "The car loader (0x422BD0) loads every car as its Hot Pursuit variant. Effect not verified."},
    {0x0E, DEV_NEXT, "cop", "Der Auto-Lader (0x422BD0) lädt jedes Auto als Cop-Variante. Wirkung ungeprüft.", "The car loader (0x422BD0) loads every car as its cop variant. Effect not verified."},
    {0x3F, DEV_NEXT, "aidumppaths", "Schreibt beim Laden der Strecke die KI-Fahrpfade als Datei heraus (0x4C9230).", "Writes the AI driving paths to a file when the track loads (0x4C9230)."},
    {0x29, DEV_NEXT, "aicops <n>", "Anzahl der Cops im Rennaufbau (0x4FBD90) - braucht einen Wert, nur über die Kommandozeile.", "Number of cops in the race setup (0x4FBD90) - needs a value, command line only."},
    {0x30, DEV_NEXT, "aicarsnochase <n>", "Setzt beim Aufbau der KI GameRules+0xD4 (Verfolgung von KI-Autos) - braucht einen Wert.", "Sets GameRules+0xD4 (chasing AI cars) when the AI is built - needs a value."},
    {0x0C, DEV_NEXT, "car <name>", "Erzwingt ein Automodell für die KI (Aufbau der KI 0x4C8270) - braucht einen Wert.", "Forces a car model for the AI (AI setup 0x4C8270) - needs a value."},
    {0x33, DEV_NEXT, "skin <n>", "Erzwingt eine Lackierung für die KI - braucht einen Wert.", "Forces a paint for the AI - needs a value."},
    {0x3E, DEV_START, "money <n>", "Startgeld neuer Profile (0x446F50, 0x533A70, 0x533F20). Im Menü: Profil → NFS-Punkte.", "Starting money of new profiles (0x446F50, 0x533A70, 0x533F20). In the menu: Profile → NFS points."},
    {0x02, DEV_START, "nosnd", "Kein Ton.", "No sound."},
    {0x08, DEV_START, "nofrontend", "Ohne Hauptmenü direkt ins Rennen (Game::Run 0x4CF7A0).", "Straight into a race without the main menu (Game::Run 0x4CF7A0)."},
    {0x09, DEV_START, "minfront", "Verkleinertes Front-End (0x45ADE0).", "Reduced front end (0x45ADE0)."},
    {0x0F, DEV_START, "fullscreen", "Vollbild erzwingen.", "Force full screen."},
    {0x11, DEV_START, "gedit", "Sprachtexte nicht aus dem Archiv laden (0x5477C0).", "Do not load the language texts from the archive (0x5477C0)."},
    {0x2D, DEV_START, "nomipmap", "Texturen ohne Mipmaps (0x52B450).", "Textures without mipmaps (0x52B450)."},
    {0x21, DEV_START, "savedata <dir>", "Eigener Ordner für Spielstände (0x53A5F0).", "Own folder for save games (0x53A5F0)."},
    {0x4C, DEV_START, "nowin2khook", "Ohne den Windows-2000-Tastatur-Hook (0x538E50).", "Without the Windows 2000 keyboard hook (0x538E50)."},
    {0x16, DEV_START, "server", "Netzwerk: als Server starten.", "Network: start as server."},
    {0x18, DEV_START, "join <ip>", "Netzwerk: einem Spiel beitreten.", "Network: join a game."},
    {0x1A, DEV_START, "dedicated", "Netzwerk: dedizierter Server.", "Network: dedicated server."},
    {0x17, DEV_START, "nographics", "Netzwerk-Server ohne Grafik.", "Network server without graphics."},
    {0x19, DEV_START, "clientname <name>", "Netzwerk: Spielername.", "Network: player name."},
    {0x1D, DEV_START, "password <pw>", "Netzwerk: Passwort.", "Network: password."},
    {0x1F, DEV_START, "gameport <n>", "Netzwerk: Port.", "Network: port."},
    {0x22, DEV_START, "dedsvrinstance <n>", "Netzwerk: Instanz des dedizierten Servers (nur eingelesen).", "Network: dedicated server instance (only parsed)."},
};
const char* const kDevDead[] = {"aiprint", "accrecord", "aidebug", "aidebugout", "noreverb", "track", "specsdump", "reflectionoff",
                                "relectionsphere", "relectioncube", "IamDrew", "cdkey", "nocdkeyauth", "gsbasequeryport", "damagefx",
                                "stats", "aicars", "enableStdOut", "aidraw", "aimap", "e3_demo", "splitscreen", "playercop", "editrender",
                                "graceperiod", "aibest", "texview", "boxes", "caminfo", "testbed", "nolangkey", "uimem", "recordBench",
                                "doBench", "aidebugcops", "ignoreexitquads", "helipaths", "debugfog", "IMEDebug", "DisableFileCache", "patchwork"};
constexpr int kDevDeadCount = sizeof(kDevDead) / sizeof(kDevDead[0]);

void DevDeadPage(Menu& m) {
    m.Title(L("TOTE SCHALTER", "DEAD SWITCHES"));
    m.Info(L("Ohne Leser", "No reader"), F("%d", kDevDeadCount).c_str(),
           L("Die EXE parst diese Schalter noch, aber kein Code fragt sie ab - die Funktionen dahinter wurden für die PC-Fassung entfernt. Darunter Reste von Benchmark, KI-Debug-Anzeigen, Spiegelungs-Modi, Nebel-Debug, E3-Demo und ein Schalter mit dem Namen eines Entwicklers (IamDrew).",
             "The EXE still parses these switches, but no code reads them - the features behind them were removed from the PC version. Among them leftovers of a benchmark, AI debug displays, reflection modes, fog debugging, an E3 demo and a switch named after a developer (IamDrew)."));
    for (int i = 0; i < kDevDeadCount; ++i) m.Info(F("-%s", kDevDead[i]).c_str(), L("tot", "dead"));
}

void DevFlagsPage(Menu& m) {
    m.Title(L("ENTWICKLER-SCHALTER", "DEVELOPER SWITCHES"));
    static const char* const kSecDe[3] = {"WIRKT SOFORT", "AB NÄCHSTEM RENNEN / AUTO", "NUR BEIM SPIELSTART (Kommandozeile)"};
    static const char* const kSecEn[3] = {"TAKES EFFECT AT ONCE", "FROM THE NEXT RACE / CAR", "ONLY AT STARTUP (command line)"};
    for (int cls = DEV_LIVE; cls <= DEV_START; ++cls) {
        m.Section(L(kSecDe[cls], kSecEn[cls]));
        for (const DevFlag& f : kDevFlags) {
            if (f.cls != cls) continue;
            std::string label = std::string("-") + f.name;
            bool v = game::GetArg(f.id);
            if (cls == DEV_START || strchr(f.name, '<')) {  // shown only: read once, or needs a value
                m.Info(label.c_str(), v ? L("an", "on") : L("aus", "off"), L(f.de, f.en));
            } else if (m.Toggle(label.c_str(), v, L(f.de, f.en))) {
                game::SetArg(f.id, v);
                if (f.id == game::ARG_OPENTREE) g_openTree = v, SaveSettings();
                m.Notify("-%s: %s", f.name, v ? L("AN", "ON") : L("AUS", "OFF"));
            }
        }
    }
    m.EndSection();
    m.Sub(L("Tote Schalter", "Dead switches"), DevDeadPage,
          L("Schalter, die das Spiel noch einliest, aber nirgends mehr abfragt.", "Switches the game still parses but no longer reads anywhere."),
          F("%d", kDevDeadCount).c_str());
}

void DevPage(Menu& m) {
    m.Title(L("ENTWICKLER", "DEVELOPER"));
    m.Sub(L("Linien in der 3D-Welt", "Lines in the 3D world"), Overlay3DPage,
          L("KI-Fahrpfade, Straßenränder, Cop-Radien, Auto-Rahmen.", "AI paths, road edges, cop radii, car boxes."), overlay3d::Any() ? L("an", "on") : nullptr);
    m.Sub(L("Entwickler-Schalter", "Developer Switches"), DevFlagsPage,
          L("Die versteckten Kommandozeilen-Schalter des Spiels (-ghost, -damage, ...).", "The game's hidden command line switches (-ghost, -damage, ...)."));
    m.Sub(L("Live-Diagnose", "Live Diagnostics"), DiagPage,
          L("Rohwerte aus dem Speicher - damit prüfen wir die RE-Adressen im laufenden Spiel.", "Raw values from memory to verify the reverse-engineered addresses in game."));
}

// Idle intro: when the front end has been idle for a while it returns code 8 and Game::Run 0x4CF7A0 plays the
// intro movie (Movie::Play 0x4D79D0, call 0x4CF9F3, cdecl(path, 1, 1)) before it reopens the main menu.
// Using this menu in the front end counts as idle for the game, so the movie kept interrupting it.
int __cdecl IdleIntroHook(const char* path, int a, int b) {
    if (S.skipIdleIntro) {
        util::Log("Intro im Leerlauf übersprungen");
        return 0;
    }
    typedef int(__cdecl * PlayFn)(const char*, int, int);
    return ((PlayFn)0x4D79D0)(path, a, b);
}

void InstallIdleIntroHook() {
    const uintptr_t site = 0x4CF9F3, target = 0x4D79D0;
    uint8_t cur[5];
    bool ok = util::Read(site, cur) && cur[0] == 0xE8 && *(int32_t*)(cur + 1) == (int32_t)(target - (site + 5));
    if (ok) {
        int32_t rel = (int32_t)((uintptr_t)&IdleIntroHook - (site + 5));
        ok = game::WriteCode(site + 1, &rel, 4);
    }
    util::Log("Intro im Leerlauf: Hook bei %08X %s", (unsigned)site, ok ? "aktiv" : "NICHT installiert (unerwartete Bytes)");
}

// Controller warning: when a DirectInput device's name is not in Controllers\definitions.ini (every XInput pad over
// Bluetooth, for example), the controller setup at 0x538714 builds a message box with text 0x7AE ("Your controller
// (%s) was not recognized properly...") and runs it modally (0x47D2E0, thiscall(0, 0), ret 8, call 0x538842).
// Afterwards it loads the profile "defaultpad"/"defaultwheel" (0x53886A). We only skip the modal run, so the default
// profile is still loaded and the box is built and destroyed as before.
int __fastcall PadWarningHook(void* box, int, int a, int b) {
    if (S.skipPadWarning) {
        util::Log("Controller-Hinweis des Spiels übersprungen (Gerät nicht in definitions.ini, Standardprofil wird geladen)");
        return 0;
    }
    typedef int(__fastcall * RunFn)(void*, int, int, int);
    return ((RunFn)0x47D2E0)(box, 0, a, b);
}

void InstallPadWarningHook() {
    const uintptr_t site = 0x538842, target = 0x47D2E0;
    uint8_t cur[5];
    bool ok = util::Read(site, cur) && cur[0] == 0xE8 && *(int32_t*)(cur + 1) == (int32_t)(target - (site + 5));
    if (ok) {
        int32_t rel = (int32_t)((uintptr_t)&PadWarningHook - (site + 5));
        ok = game::WriteCode(site + 1, &rel, 4);
    }
    util::Log("Controller-Hinweis: Hook bei %08X %s", (unsigned)site, ok ? "aktiv" : "NICHT installiert (unerwartete Bytes)");
}

// Pad support (driving + the game's own menus) lives in pad.cpp; this only hands it the frame's state.
void PadFrame(bool menuOpen, double now) {
    replay::Info ri = replay::Get();
    bool inRace = ri.race || ri.controls, driving = ri.race && !ri.paused;
    pad::Frame(menuOpen, g_freecam, ap::cfg.on, inRace, driving, now);
}

void PadPage(Menu& m) {
    m.Title(L("CONTROLLER", "CONTROLLER"));
    PadState p = input::Pad();
    m.Info(L("Controller", "Pad"), p.ok ? L("verbunden (XInput 1)", "connected (XInput 1)") : L("keiner gefunden", "none found"),
           L("Es zählt der erste XInput-Controller (Xbox und alles, was sich als Xbox-Pad meldet, auch über Bluetooth). Ein später angesteckter Controller ist nach spätestens einer halben Sekunde da - in den Menüs und beim Fahren.",
             "The first XInput pad counts (Xbox pads and anything that reports as one, also over Bluetooth). A pad plugged in later is there within half a second - in the menus and while driving."));
    if (m.Toggle(L("Fahren mit dem Controller", "Drive with the pad"), pad::cfg.drive,
                 L("RT Gas, LT Bremse, linker Stick lenken, A Handbremse, B Rückblick, Y Kamera, LB/RB schalten, X halten = zurück auf die Straße, L3 Hupe, rechter Stick umsehen, Start = Pause. Als Cop am Steuerkreuz: hoch Hubschrauber, links Sperre, rechts Verstärkung. Die Tastatur geht weiter.",
                 "RT gas, LT brake, left stick steer, A handbrake, B look back, Y camera, LB/RB shift, hold X = back onto the road, L3 horn, right stick look, Start = pause. As a cop on the D-pad: up helicopter, left roadblock, right backup. The keyboard keeps working.")))
        SaveSettings();
    if (pad::cfg.drive) {
        if (m.Float(L("Lenk-Totzone", "Steering dead zone"), pad::cfg.deadzone, 0.0f, 0.4f, 0.01f, "%.2f",
                    L("Wie weit der Stick aus der Mitte muss, bevor gelenkt wird. Abgenutzte Sticks brauchen mehr.",
                      "How far the stick has to leave the centre before the car steers. Worn sticks need more.")))
            SaveSettings();
        if (m.Float(L("Lenkkurve", "Steering curve"), pad::cfg.curve, 1.0f, 3.0f, 0.05f, "%.2f",
                    L("1 = linear. Höher = feiner um die Mitte, voller Einschlag erst am Anschlag. Hilft gegen Zappeln bei hohem Tempo.",
                      "1 = linear. Higher = finer around the centre, full lock only at the end. Helps against twitching at speed.")))
            SaveSettings();
        if (m.Float(L("Trigger-Totzone", "Trigger dead zone"), pad::cfg.triggerDz, 0.0f, 0.3f, 0.01f, "%.2f"))
            SaveSettings();
        if (m.Toggle(L("Pad-Belegung des Spiels stumm", "Mute the game's own pad mapping"), pad::cfg.muteGamePad,
                     L("Das Spiel liest denselben Controller zusätzlich über DirectInput (Standard: Knopf 1 = Bremse, Knopf 2 = Gas). An = dessen Knöpfe zählen nicht mehr, damit A nicht gleichzeitig bremst. Lenkrad-Nutzer mit Xbox-Pad daneben schalten das aus.",
                       "The game also reads the same pad through DirectInput (default: button 1 = brake, button 2 = gas). On = its buttons no longer count, so A does not brake at the same time. Wheel users with an Xbox pad next to it switch this off.")))
            SaveSettings();
        m.Info(L("Fährt gerade", "Driving now"), pad::DrivingActive() ? L("ja", "yes") : L("nein", "no"));
    }
    if (m.Toggle(L("Controller in den Spielmenüs", "Pad in the game's menus"), pad::cfg.menus,
                 L("Das Spiel kann den Controller nur zum Fahren - Hauptmenü, Garage, Optionen, Pausemenü, Ergebnisse und Replay gingen nur mit der Tastatur. An = Steuerkreuz/linker Stick bewegt, A bestätigt (auf Auto-, Farb- und Streckenwahl drückt A gleich „Weiter“), B drückt „Zurück“, Start = „Weiter“ bzw. Pause/Weiter im Rennen. Farbwahl und Fahrtrichtung: links/rechts wählt, hoch/runter wechselt die Zeile.",
                   "The game only uses the pad for driving - main menu, garage, options, pause menu, results and replay were keyboard only. On = D-pad/left stick moves, A confirms (on the car, colour and track pickers A presses \"Next\" right away), B presses \"Back\", Start = \"Next\" or pause/resume in a race. Colour and track direction: left/right picks, up/down changes the row.")))
        SaveSettings();
    if (pad::cfg.menus && pad::MenuContext()[0])
        m.Info(L("Menü-Kontext", "Menu context"), pad::MenuContext());
}

void SettingsPage(Menu& m) {
    m.Title(L("EINSTELLUNGEN", "SETTINGS"));
    const char* langs[] = {"English", "Deutsch"};
    m.List(L("Sprache", "Language"), S.lang, langs, 2);
    m.Sub(L("Controller", "Controller"), PadPage, L("Fahren mit Xbox-Belegung, Controller in den Spielmenüs, Lenkkurve", "Driving with an Xbox layout, pad in the game's menus, steering curve"));
    int unit = S.kmh ? 0 : 1;
    const char* units[] = {"km/h", "mph"};
    if (m.List(L("Einheit", "Unit"), unit, units, 2)) S.kmh = unit == 0;
    m.Section(L("Aussehen des Menüs", "Look of the menu"));
    const char* themesDe[] = {"Polizei-Blau", "Sirenen-Rot", "Hot-Pursuit-Orange", "Gift-Grün", "Neon-Lila", "Weiß"};
    const char* themesEn[] = {"Police Blue", "Siren Red", "Hot Pursuit Orange", "Toxic Green", "Neon Purple", "White"};
    m.List(L("Farbschema", "Colour theme"), S.theme, S.lang == 1 ? themesDe : themesEn, kThemeCount < 6 ? kThemeCount : 6);
    int side = S.rightSide ? 1 : 0;
    const char* sides[] = {L("Links", "Left"), L("Rechts", "Right")};
    if (m.List(L("Position", "Position"), side, sides, 2)) S.rightSide = side == 1;
    m.Float(L("Größe", "Size"), S.scale, 0.6f, 1.6f, 0.05f, "%.2fx");
    m.Toggle(L("Abschnitte als Untermenüs", "Sections as submenus"), S.foldSections,
             L("Wie bei Menyoo: Jede Kategorie zeigt ihre Abschnitte (z. B. Garage → Dein Auto, Cut-Content, Andere) als eigene Einträge, die man aufklappt. Aus = alles auf einer langen Seite mit Überschriften.",
               "Like Menyoo: every category lists its sections (e.g. Garage → Your Car, Cut Content, Others) as entries you open. Off = everything on one long page with headers."));
    m.Section(L("Anzeigen im Rennen", "Panels in the race"));
    m.Toggle(L("Info-Overlay", "Info overlay"), S.overlay, L("Zeigt Verfolgungs-Countdown und aktive Funktionen am Bildschirmrand.", "Shows the pursuit countdown and active features at the screen edge."));
    m.Toggle(L("Tacho im Overlay", "Speedometer in overlay"), S.overlaySpeed);
    m.Toggle(L("Telemetrie-Panel", "Telemetry panel"), S.telemetry,
             L("Panel unten links wie in BeamNG: Auto von oben mit Schaden pro Zone und platten Reifen, Tempo, Gang, Drehzahl, Masse, Schräglaufwinkel und G-Kräfte.",
               "Panel at the bottom left like in BeamNG: top view of the car with damage per zone and flat tyres, speed, gear, rpm, mass, slip angle and g-forces."));
    m.Section(L("VERHALTEN", "BEHAVIOUR"));
    m.Toggle(L("Spiel pausieren im Menü", "Pause game in menu"), S.pauseInMenu, L("Hält die Simulation an, solange das Menü offen ist (nur im Rennen).", "Pauses the simulation while the menu is open (races only)."));
    m.Toggle(L("Spieleingaben blockieren", "Block game input"), S.blockInput, L("Pfeiltasten und Controller steuern nur das Menü, nicht das Auto.", "Arrow keys and pad only control the menu, not the car."));
    m.Toggle(L("Kein Intro im Hauptmenü", "No intro in the main menu"), S.skipIdleIntro,
             L("Steht man eine Weile im Hauptmenü (auch wenn man nur dieses Menü bedient), spielt das Spiel sein Intro ab. An = das Hauptmenü kommt sofort wieder, ohne Film.",
               "After a while in the main menu (even while you only use this menu) the game plays its intro. On = the main menu comes straight back without the movie."));
    m.Toggle(L("Kein Controller-Hinweis beim Start", "No controller warning at start"), S.skipPadWarning,
             L("Kennt das Spiel den Namen deines Controllers nicht (z. B. Xbox-Pad über Bluetooth), zeigt es beim Start „wurde nicht richtig erkannt“ und lädt dann sein Standard-Pad-Profil. An = nur die Meldung fällt weg, das Profil wird weiter geladen. Wirkt ab dem nächsten Spielstart.",
               "If the game does not know your controller's name (e.g. an Xbox pad over Bluetooth) it shows \"was not recognized properly\" at start and then loads its default pad profile. On = only the message goes away, the profile is still loaded. Takes effect from the next game start."));
    m.Section(L("TASTEN", "KEYS"), L("Die Tastenbelegung. Ändern in scripts\\HP2Menu.ini.", "The key bindings. Change them in scripts\\HP2Menu.ini."));
    m.Info(L("Menü", "Menu"), (KeyName(S.toggleVk) + L("  /  Pad: RB + links", "  /  pad: RB + left")).c_str());
    m.Info("Boost", KeyName(S.boostVk).c_str());
    m.Info("Bullet-Time", KeyName(S.slowVk).c_str());
    m.Info(L("Sprung", "Jump"), KeyName(S.jumpVk).c_str());
    m.Info(g_f7Mode ? "Freecam" : L("Fotomodus", "Photo mode"), (KeyName(S.freecamVk) + L("  /  Pad: RB + rechts", "  /  pad: RB + right")).c_str());
    m.Info("Screenshot", (KeyName(S.shotVk) + L("  /  Pad: RB + runter", "  /  pad: RB + down")).c_str());
    m.Info("Autopilot", (KeyName(S.apVk) + L("  /  Pad: RB + hoch", "  /  pad: RB + up")).c_str());
    m.EndSection();
    if (m.Action(L("Einstellungen speichern", "Save settings"))) {
        SaveSettings();
        m.Notify(L("Gespeichert in scripts\\HP2Menu.ini", "Saved to scripts\\HP2Menu.ini"));
    }
}

void DumpDiag();

void DiagPage(Menu& m) {
    m.Title(L("LIVE-DIAGNOSE", "LIVE DIAGNOSTICS"));
    m.Info(L("Spiel-Build", "Game build"), game::Ok() ? "2002-11-21 (OK)" : L("unbekannt", "unknown"));
    m.Info("g_Game", F("%08X", (unsigned)game::GameObj()).c_str(), L("Wurzelobjekt bei 0x83C024.", "Root object at 0x83C024."));
    m.Info(L("CarManager / Autos", "CarManager / cars"), F("%08X / %d", (unsigned)game::CarManager(), game::CarCount()).c_str());
    uintptr_t car = game::PlayerCar();
    m.Info(L("Spieler-Slot / Auto", "Player slot / car"), F("%d / %08X", game::PlayerIndex(), (unsigned)car).c_str());
    if (car) {
        m.Info(L("Body / Modell", "Body / model"), F("%08X / %08X", (unsigned)game::Body(car), (unsigned)util::Ptr(car + game::CAR_MODEL)).c_str());
        m.Info(L("|v| / vorwärts", "|v| / forward"), F("%.1f / %.1f m/s", game::SpeedMps(car), game::ForwardMps(car)).c_str());
        m.Info(L("Gang (roh) / Drehzahl", "Gear (raw) / RPM"), F("%d / %.0f", game::Gear(car), game::Rpm(car)).c_str(), L("0 = R, 1 = N, 2 = erster Gang.", "0 = R, 1 = N, 2 = first gear."));
        m.Info(L("Schaden", "Damage"), F("%.1f %%", game::DamagePercent(car)).c_str());
    }
    m.Info(L("Schwerkraft", "Gravity"), F("%.2f m/s²", game::GetGravity()).c_str());
    m.Info(L("Kamera-Auto / Matrix", "Camera car / matrix"),
           F("%d / %s", game::ViewCar(), game::AxisMode() < 0 ? L("lernt", "learning") : game::AxisMode() == 0 ? L("Zeilen", "rows") : L("Spalten", "columns")).c_str(),
           L("GameRules+0xCC und das gelernte Layout der Rotationsmatrix (für 'vor/hinter mich').",
             "GameRules+0xCC and the learned rotation matrix layout (used for 'in front of / behind me')."));
    m.Info(L("Sim-Tick / Zeitfaktor", "Sim tick / time scale"), F("%d / %.2f", util::ReadOr<int>(game::kSimTick, 0), util::ReadOr<float>(game::kTimeScale, 0)).c_str());
    m.Info(L("Threads Frame / Tick", "Threads frame / tick"), F("%u / %u", g_frameTid, g_tickTid).c_str());
    if (m.Action(L("Diagnose ins Log schreiben", "Write diagnostics to log"), L("Schreibt alle Autos, Slots und Verfolgungen nach scripts\\HP2Menu.log.", "Writes all cars, slots and pursuits to scripts\\HP2Menu.log."))) {
        DumpDiag();
        m.Notify(L("Diagnose geschrieben: scripts\\HP2Menu.log", "Diagnostics written: scripts\\HP2Menu.log"));
    }
}

void DumpDiag() {
    util::Log("===== DIAGNOSE =====");
    util::Log("build ok=%d g_Game=%08X frameTid=%u tickTid=%u gravity=%.3f", game::Ok(), (unsigned)game::GameObj(), g_frameTid, g_tickTid, game::GetGravity());
    uintptr_t gr = game::Sub(game::GAME_GAMERULES);
    int slots = gr ? util::ReadOr<int>(gr + game::GR_SLOTCOUNT, -1) : -1;
    util::Log("GameRules=%08X slots=%d difficulty=%d views=%d viewCar=%d/%d axis=%d", (unsigned)gr, slots,
              gr ? util::ReadOr<int>(gr + game::GR_DIFFICULTY, -1) : -1, gr ? util::ReadOr<int>(gr + game::GR_VIEWCOUNT, -1) : -1,
              gr ? util::ReadOr<int>(gr + game::GR_VIEWCAR, -1) : -1, gr ? util::ReadOr<int>(gr + game::GR_VIEWCAR + 4, -1) : -1,
              game::AxisMode());
    int shown = game::CarCount() > slots ? game::CarCount() : slots;
    for (int i = 0; i < shown && i < game::kMaxCars; ++i) {
        uintptr_t s = gr + game::GR_SLOTS + i * game::GR_SLOTSTRIDE;
        int model = util::ReadOr<int>(s + 0x3C, -1);
        const char* name = game::ModelName(model);
        util::Log("  slot %2d: human=%d net=%d cop=%d model=%d (%s)%s", i, util::ReadOr<int>(s, -1), util::ReadOr<int>(s + 4, -1),
                  util::ReadOr<int>(s + 8, -1), model, name ? name : "?", i >= slots ? " [ohne Startplatz]" : "");
    }
    uintptr_t cm = game::CarManager();
    util::Log("CarManager=%08X count=%d (+8: %d)", (unsigned)cm, game::CarCount(), cm ? util::ReadOr<int>(cm + 8, -1) : -1);
    for (int i = 0; i < game::kMaxCars; ++i) {
        uintptr_t raw = cm ? util::Ptr(cm + game::CM_CARS + i * 4) : 0;
        if (!raw) continue;
        uintptr_t car = game::CarAt(i);
        util::Log("  car %2d: %08X vt=%08X ok=%d body=%08X model=%08X |v|=%.2f gear=%d rpm=%.0f dmg=%.1f flat=%d", i, (unsigned)raw,
                  (unsigned)util::ReadOr<uintptr_t>(raw, 0), car != 0, (unsigned)game::Body(car),
                  (unsigned)(car ? util::Ptr(car + game::CAR_MODEL) : 0), game::SpeedMps(car), game::Gear(car), game::Rpm(car),
                  game::DamagePercent(car), car ? util::ReadOr<uint8_t>(car + game::CAR_FLATTIRES, 0) : -1);
    }
    for (int i = 0; i < 2; ++i) {
        game::Chase c = game::GetChase(i);
        util::Log("  chase %d: phase=%d level=%d total=%d remain=%d hold=%d result=%d target=%08X", i, c.phase, c.level, c.total,
                  c.remain, c.hold, c.result, (unsigned)c.target);
    }
    uintptr_t ai = game::AISystem();
    if (ai)
        util::Log("AI=%08X vt=%08X (InitializeRace-vtable %08X) threat=%.1f bustR=%.1f bustV=%.1f bustT=%.1f radarT=%.1f glue=%.2f/%.2f speed=%.2f", (unsigned)ai, (unsigned)util::ReadOr<uintptr_t>(ai, 0), (unsigned)game::kAISystemVtable,
                  util::ReadOr<float>(ai + game::AI_THREAT_RADIUS, 0), util::ReadOr<float>(ai + game::AI_BUST_RADIUS, 0),
                  util::ReadOr<float>(ai + game::AI_BUST_SPEED, 0), util::ReadOr<float>(ai + game::AI_BUST_TIME, 0),
                  util::ReadOr<float>(ai + game::AI_RADAR_TIME, 0), util::ReadOr<float>(ai + game::AI_GLUE_SLOWDOWN, 0),
                  util::ReadOr<float>(ai + game::AI_GLUE_SPEEDUP, 0), util::ReadOr<float>(ai + game::AI_OVERALL_SPEED, 0));
    util::Log("tick=%d paused=%d timeScale=%.2f clock=%.2f raceClock=%d started=%d running=%d freezeCops=%d copsWin=%d",
              util::ReadOr<int>(game::kSimTick, 0), util::ReadOr<uint8_t>(game::kSimPaused, 0),
              util::ReadOr<float>(game::kTimeScale, 0), util::ReadOr<float>(game::kSimClock, 0),
              util::ReadOr<int>(game::kRaceClockTicks, 0), util::ReadOr<uint8_t>(game::kRaceStarted, 0),
              util::ReadOr<uint8_t>(game::kRaceClockRunning, 0), util::ReadOr<int>(game::kFreezeCops, 0),
              util::ReadOr<uint8_t>(game::kForceCopsWin, 0));
    util::Log("====================");
}

// ------------------------------------------------------------------------------ overlay
DWORD DamageColor(float pct) {
    if (pct < 0.0f) return RGBA(90, 90, 90, 200);
    float t = pct / 100.0f;
    if (t < 0.5f) return RGBA((int)(60 + 360 * t), (int)(200 + 20 * t), (int)(90 - 60 * t), 230);
    t = (t - 0.5f) * 2.0f;
    return RGBA((int)(240 - 10 * t), (int)(210 - 150 * t), (int)(60 - 10 * t), 230);
}

void Disc(Renderer& r, float cx, float cy, float rad, DWORD c) {
    const int n = 32;
    for (int k = 0; k < n; ++k) {
        float a0 = 6.2831853f * k / n, a1 = 6.2831853f * (k + 1) / n;
        r.Tri(cx, cy, cx + std::cos(a0) * rad, cy + std::sin(a0) * rad, cx + std::cos(a1) * rad, cy + std::sin(a1) * rad, c);
    }
}

void DrawTelemetry(Renderer& r) {
    if (!S.telemetry || !game::Ok() || g_hideHud) return;
    uintptr_t car = game::PlayerCar();
    if (!car) return;
    const float s = r.Scale();
    const float W = 400 * s, H = 200 * s, pad = 10 * s;
    const float x = 30 * s, y = r.Height() - H - 40 * s;
    const DWORD dim = RGBA(170, 170, 170), white = RGBA(255, 255, 255);
    r.Rect(x, y, W, H, RGBA(0, 0, 0, 165));
    r.Text(x + pad, y + pad * 0.6f, FONT_SMALL, L("TELEMETRIE", "TELEMETRY"), dim);

    // top view, nose up: 0 front bumper, 1 hood, 2/3 front quarters, 4/5 doors, 6 rear bumper, 7 trunk, 8/9 rear quarters
    const float cw = 74 * s, ch = 148 * s, cx = x + pad + 10 * s, cy = y + 36 * s, gap = 1.5f * s;
    struct Box { int zone; float x, y, w, h; } boxes[] = {
        {0, 0.15f, 0.00f, 0.70f, 0.08f}, {2, 0.00f, 0.08f, 0.25f, 0.27f}, {1, 0.25f, 0.08f, 0.50f, 0.27f}, {3, 0.75f, 0.08f, 0.25f, 0.27f},
        {4, 0.00f, 0.35f, 0.25f, 0.30f}, {-1, 0.25f, 0.35f, 0.50f, 0.30f}, {5, 0.75f, 0.35f, 0.25f, 0.30f},
        {8, 0.00f, 0.65f, 0.25f, 0.27f}, {7, 0.25f, 0.65f, 0.50f, 0.27f}, {9, 0.75f, 0.65f, 0.25f, 0.27f}, {6, 0.15f, 0.92f, 0.70f, 0.08f},
    };
    for (const Box& bx : boxes) {
        DWORD c = bx.zone < 0 ? RGBA(40, 40, 40, 230) : DamageColor(game::ZoneDamagePercent(car, bx.zone));
        r.Rect(cx + bx.x * cw + gap, cy + bx.y * ch + gap, bx.w * cw - 2 * gap, bx.h * ch - 2 * gap, c);
    }
    unsigned flat = game::FlatTyres(car);
    const float ww = 7 * s, wh = 26 * s;
    const float wx[4] = {cx - ww - 2 * s, cx + cw + 2 * s, cx - ww - 2 * s, cx + cw + 2 * s};
    const float wy[4] = {cy + 0.13f * ch, cy + 0.13f * ch, cy + 0.70f * ch, cy + 0.70f * ch};
    for (int w = 0; w < 4; ++w) r.Rect(wx[w], wy[w], ww, wh, (flat >> w) & 1 ? RGBA(255, 60, 50) : RGBA(210, 210, 210, 220));

    // numbers
    float tx = cx + cw + 26 * s, ty = y + 30 * s, lh = r.LineHeight(FONT_SMALL) * 1.02f;
    int gear = game::Gear(car);
    std::string g = gear == 0 ? "R" : gear == 1 ? "N" : F("%d", gear - 1);
    float rpm = game::Rpm(car), red = (float)util::ReadOr<int>(car + game::CAR_REDLINE, 0);
    float lv[3] = {0, 0, 0};
    util::Read(car + game::CAR_LOCALVEL, lv);
    float sp = game::SpeedMps(car), slip = sp > 2.0f ? std::atan2(lv[0], std::fabs(lv[2])) * 57.29578f : 0.0f;
    float dmg = game::DamagePercent(car);
    r.Text(tx, ty, FONT_SMALL, F("%.0f %s", ToUnit(sp), Unit()).c_str(), white); ty += lh;
    r.Text(tx, ty, FONT_SMALL, F(L("Gang %s  ·  %.0f U/min", "Gear %s  ·  %.0f rpm"), g.c_str(), rpm).c_str(), white); ty += lh;
    float bw = 150 * s, fill = red > 100.0f ? rpm / red : 0.0f;
    if (fill > 1.0f) fill = 1.0f;
    r.Rect(tx, ty + 2 * s, bw, 6 * s, RGBA(255, 255, 255, 40));
    r.Rect(tx, ty + 2 * s, bw * fill, 6 * s, fill > 0.92f ? RGBA(255, 70, 60) : RGBA(120, 200, 255));
    ty += 14 * s;
    r.Text(tx, ty, FONT_SMALL, F(L("Masse %.0f kg", "Mass %.0f kg"), util::ReadOr<float>(car + game::CAR_MASS, 0.0f)).c_str(), dim); ty += lh;
    r.Text(tx, ty, FONT_SMALL, F(L("Schräglauf %+.1f°", "Slip angle %+.1f°"), slip).c_str(), std::fabs(slip) > 12.0f ? RGBA(255, 200, 90) : dim); ty += lh;
    r.Text(tx, ty, FONT_SMALL, F(L("Schaden %s", "Damage %s"), dmg >= 0 ? F("%.0f %%", dmg).c_str() : "-").c_str(), dim); ty += lh;
    r.Text(tx, ty, FONT_SMALL, F(L("Vertikal %.2f g", "Vertical %.2f g"), g_tel.ver).c_str(), dim);

    // g-g diagram: right = lateral to the right, up = accelerating
    const float gr = 46 * s, gx = x + W - gr - pad - 4 * s, gy = y + H * 0.5f + 4 * s, range = 1.5f;
    Disc(r, gx, gy, gr, RGBA(255, 255, 255, 22));
    Disc(r, gx, gy, gr / range, RGBA(255, 255, 255, 22));
    Disc(r, gx, gy, gr * 0.5f / range, RGBA(255, 255, 255, 22));
    r.Rect(gx - gr, gy - 0.5f * s, 2 * gr, 1 * s, RGBA(255, 255, 255, 60));
    r.Rect(gx - 0.5f * s, gy - gr, 1 * s, 2 * gr, RGBA(255, 255, 255, 60));
    float dx = g_tel.lat / range, dy = -g_tel.lon / range, dl = std::sqrt(dx * dx + dy * dy);
    if (dl > 1.0f) dx /= dl, dy /= dl;
    Disc(r, gx + dx * gr, gy + dy * gr, 4.5f * s, RGBA(255, 200, 60));
    r.Text(gx, gy + gr + 4 * s, FONT_SMALL, F(L("quer %.2f  längs %+.2f g", "lat %.2f  long %+.2f g"), std::fabs(g_tel.lat), g_tel.lon).c_str(), dim, ALIGN_CENTER, 0.85f);
    r.Text(gx, y + pad * 0.6f, FONT_SMALL, F(L("max %.2f g", "peak %.2f g"), g_tel.peak).c_str(), dim, ALIGN_CENTER, 0.85f);
}

void DrawOverlay(Renderer& r, bool bullet) {
    if (!S.overlay || !game::Ok() || g_hideHud) return;
    const float s = r.Scale();
    std::vector<std::pair<std::string, DWORD>> lines;
    uintptr_t car = game::PlayerCar();
    if (S.overlaySpeed && car) {
        int gear = game::Gear(car);
        std::string g = gear == 0 ? "R" : gear == 1 ? "N" : F("%d", gear - 1);
        lines.push_back({F(L("%.0f %s  ·  Gang %s  ·  %.0f U/min", "%.0f %s  ·  gear %s  ·  %.0f rpm"), ToUnit(game::SpeedMps(car)), Unit(), g.c_str(), game::Rpm(car)),
                         RGBA(255, 255, 255)});
    }
    for (int i = 0; i < 2; ++i) {
        game::Chase c = game::GetChase(i);
        if (c.phase != 1 && c.phase != 2) continue;
        float pct = c.total > 0 ? 100.0f * c.remain / c.total : 0.0f;
        bool held = c.remain < c.hold;
        lines.push_back({F(L("VERFOLGUNG  Stufe %d  ·  %.1f s  (%.0f %%)%s", "PURSUIT  level %d  ·  %.1f s  (%.0f %%)%s"), c.level, c.remain / 60.0f, pct,
                           held ? L("  ·  HÄLT", "  ·  HOLDING") : ""),
                         held ? RGBA(255, 120, 120) : RGBA(140, 190, 255)});
    }
    if (cinema::Active())
        lines.push_back({cinema::cfg.log ? F(L("KINO-KAMERA  ·  %d  ·  %s  ·  %s", "CINEMA CAMERA  ·  %d  ·  %s  ·  %s"), cinema::ShotCount(),
                                             cinema::ShotDetail(S.lang == 1), cinema::LiveInfo(S.lang == 1))
                                         : F(L("KINO-KAMERA  ·  %d  ·  %s", "CINEMA CAMERA  ·  %d  ·  %s"), cinema::ShotCount(), cinema::ShotDetail(S.lang == 1)),
                         RGBA(255, 160, 255)});
    {
        replay::Info ri = replay::Get();
        if (ri.controls)
            lines.push_back({F(L("REPLAY  %s / %s  ·  %gx%s", "REPLAY  %s / %s  ·  %gx%s"), Clock(ri.count).c_str(), Clock(ri.limit).c_str(), ri.speed,
                               ri.paused ? L("  ·  PAUSE", "  ·  PAUSED") : ""), RGBA(255, 210, 120)});
    }
    if (g_freecam) {
        std::string what = g_pathPlay ? F(L("KAMERAFAHRT %.1f / %.0f s", "CAMERA PATH %.1f / %.0f s"), g_pathLoop ? fmodf(g_pathT, g_pathDur) : g_pathT, g_pathDur)
                           : g_ccCar ? F(L("AUTO-KAMERA: %s", "CAR CAMERA: %s"), CcName(g_ccMode))
                                     : F(L("FREECAM  ·  %.0f m/s", "FREECAM  ·  %.0f m/s"), g_fcSpeed);
        lines.push_back({F("%s  ·  FOV %.0f°%s%s", what.c_str(), g_fcFov, g_path.keys.empty() || g_pathPlay ? "" : F(L("  ·  %d Keyframes", "  ·  %d keyframes"), (int)g_path.keys.size()).c_str(),
                           TimeFrozen() ? L("  ·  ZEIT STEHT", "  ·  TIME FROZEN") : ""), RGBA(255, 160, 255)});
    }
    if (ap::cfg.on) {
        ap::Status st = ap::GetStatus();
        lines.push_back({F(L("AUTOPILOT %.0f %s  ·  %s", "AUTOPILOT %.0f %s  ·  %s"), ToUnit(st.planned), Unit(), ap::StateName(st.state, S.lang == 1)), RGBA(120, 255, 200)});
    }
    if (g_freezeAI) lines.push_back({L("KI ANGEHALTEN", "AI FROZEN"), RGBA(120, 220, 255)});
    else if (g_freezeCopsOn) lines.push_back({L("COPS EINGEFROREN", "COPS FROZEN"), RGBA(120, 220, 255)});
    if (g_bustMode == 2) lines.push_back({L("UNVERHAFTBAR", "UNBUSTABLE"), RGBA(120, 255, 160)});
    else if (g_bustMode == 1) lines.push_back({L("KEINE FESTNAHME", "NO BUSTS"), RGBA(120, 255, 160)});
    if (g_radarRev.active) lines.push_back({L("RADAR AUS", "RADAR OFF"), RGBA(120, 255, 160)});
    if (g_noDamage) lines.push_back({L("UNZERSTÖRBAR", "INDESTRUCTIBLE"), RGBA(120, 255, 160)});
    if (g_endlessChase) lines.push_back({L("VERFOLGUNG ENDLOS", "ENDLESS PURSUIT"), RGBA(255, 200, 120)});
    if (g_levelLock) lines.push_back({F(L("STUFE %d FIXIERT", "LEVEL %d LOCKED"), g_levelLock), RGBA(255, 200, 120)});
    if (bullet) lines.push_back({F("BULLET-TIME %.2fx", g_bulletFactor), RGBA(255, 230, 120)});
    else if (g_slowmo) lines.push_back({F(L("ZEITFAKTOR %.2fx", "TIME SCALE %.2fx"), g_slowmoFactor), RGBA(255, 230, 120)});
    if (g_gravityMul != 1.0f) lines.push_back({F(L("SCHWERKRAFT %.2fx", "GRAVITY %.2fx"), g_gravityMul), RGBA(255, 230, 120)});
    if (g_freezeRaceClock) lines.push_back({L("RENNUHR ANGEHALTEN", "RACE CLOCK FROZEN"), RGBA(255, 230, 120)});
    if (g_glueSlow.active) lines.push_back({L("GUMMIBAND AUS", "NO RUBBER BANDING"), RGBA(200, 160, 255)});
    if (g_field) lines.push_back({g_fieldPower < 0 ? L("MAGNET", "MAGNET") : L("KRAFTFELD", "FORCE FIELD"), RGBA(255, 140, 220)});
    if (g_orbit) lines.push_back({"ORBIT", RGBA(255, 140, 220)});
    if (g_bounce) lines.push_back({L("HÜPFEN", "BOUNCE"), RGBA(255, 140, 220)});
    if (g_flats) lines.push_back({L("REIFENPLATZER", "FLAT TYRES"), RGBA(255, 140, 220)});
    if (g_chaos) {
        int t = util::ReadOr<int>(game::kSimTick, 0);
        std::string c = g_chaosCur >= 0 ? F("CHAOS: %s  ·  %d s", S.lang == 1 ? kChaos[g_chaosCur].de : kChaos[g_chaosCur].en, (g_chaosEnd - t + 59) / 60)
                                        : F(L("CHAOS  ·  nächster in %d s", "CHAOS  ·  next in %d s"), (g_chaosNext - t + 59) / 60 > 0 ? (g_chaosNext - t + 59) / 60 : 0);
        lines.push_back({c, RGBA(255, 90, 90)});
    }
    if (g_frozenMask) {
        int n = 0;
        for (uint32_t b = g_frozenMask; b; b &= b - 1) ++n;
        lines.push_back({F(L("%d AUTOS FESTGEHALTEN", "%d CARS HELD"), n), RGBA(255, 140, 220)});
    }
    if (g_spectate >= 0) lines.push_back({(L("ZUSCHAUER: ", "SPECTATING: ") + CarLabel(g_spectate)).c_str(), RGBA(255, 255, 255)});
    if (g_tune.Active() || phys::Active()) lines.push_back({L("LIVE-TUNING AKTIV", "LIVE TUNING ACTIVE"), RGBA(200, 160, 255)});
    if (lines.empty()) return;

    float sh = r.LineHeight(FONT_SMALL), pad = 8.0f * s;
    float x = g_menu.rightSide ? 30.0f * s : r.Width() - 30.0f * s;
    float y = r.Height() * 0.22f;
    for (auto& l : lines) {
        float w = r.TextWidth(FONT_SMALL, l.first.c_str()) + 2 * pad;
        float bx = g_menu.rightSide ? x : x - w;
        r.Rect(bx, y, w, sh + 6 * s, RGBA(0, 0, 0, 150));
        r.Rect(g_menu.rightSide ? bx : bx + w - 3 * s, y, 3 * s, sh + 6 * s, l.second);
        r.Text(bx + pad, y + 3 * s, FONT_SMALL, l.first.c_str(), l.second);
        y += sh + 10 * s;
    }
}

// returns the time scale the automatic slow motion wants right now, or -1
float AutoSlowWant(bool menuOpen) {
    static uintptr_t lastCar = 0;
    static int lastTick = 0, airTicks = 0;
    static float lastFwd = 0;
    static bool flightDone = false;
    static double crashCool = 0;
    double now = util::Seconds();
    uintptr_t car = game::PlayerCar();
    if (!g_autoSlow || !car || menuOpen || g_freecam) {
        lastCar = 0;
        g_autoSlowUntil = 0;
        return -1.0f;
    }
    int tick = util::ReadOr<int>(game::kSimTick, 0);
    float fwd = fabsf(util::ReadOr<float>(car + game::CAR_SIGNEDSPEED, 0.0f));
    if (car != lastCar || tick < lastTick) {
        lastCar = car, lastTick = tick, lastFwd = fwd, airTicks = 0, flightDone = false;
        return -1.0f;
    }
    int dt = tick - lastTick;
    if (dt > 0) {
        bool air = true;
        for (int w = 0; w < 4 && air; ++w)
            if (util::ReadOr<uint8_t>(car + 0x79C + w * 0x128 + 0x100, 1)) air = false;
        airTicks = air ? airTicks + dt : 0;
        if (!air) flightDone = false;
        if (g_autoSlowJump && air && airTicks >= 12 && !flightDone && now >= g_autoSlowUntil) {  // 0.2 s in the air
            flightDone = true;
            g_autoSlowUntil = now + g_autoSlowSecs;
            g_autoSlowWhy = "jump";
        }
        float decel = (lastFwd - fwd) * 60.0f / dt;  // m/s^2 along the car (landings barely change it)
        if (g_autoSlowCrash && lastFwd > 12.0f && decel > 60.0f && now >= crashCool && now >= g_autoSlowUntil) {
            g_autoSlowUntil = now + g_autoSlowSecs;
            crashCool = g_autoSlowUntil + 1.5;
            g_autoSlowWhy = "crash";
        }
        lastTick = tick, lastFwd = fwd;
    }
    double left = g_autoSlowUntil - now;
    if (left <= 0) return -1.0f;
    const double ease = 0.35;  // the last moment blends back to normal speed
    if (left < ease) return (float)(g_autoSlowFactor + (1.0 - g_autoSlowFactor) * (1.0 - left / ease));
    return g_autoSlowFactor;
}

bool ApplyTimeScale(bool menuOpen, bool inRace) {
    if (replay::ControlsActive()) {  // the replay sets the time scale itself every frame (0x48A820)
        g_timeTouched = false;
        return false;
    }
    bool bullet = inRace && g_bulletTime && g_in.slowHeld && !menuOpen && !g_freecam;
    float want = -1.0f;
    if ((menuOpen && S.pauseInMenu && inRace) || (g_freecam && g_fcFreeze && inRace)) want = 0.0f;
    else if (bullet) want = g_bulletFactor;
    else if (float a = inRace ? AutoSlowWant(menuOpen) : -1.0f; a >= 0.0f) want = g_slowmo ? (a < g_slowmoFactor ? a : g_slowmoFactor) : a;
    else if (g_slowmo) want = g_slowmoFactor;
    if (want >= 0.0f) {
        if (util::ReadOr<float>(game::kTimeScale, 1.0f) != want) util::Write<float>(game::kTimeScale, want);
        g_timeTouched = true;
    } else if (g_timeTouched) {
        util::Write<float>(game::kTimeScale, 1.0f);
        g_timeTouched = false;
    }
    return bullet;
}

void ApplyGravity() {
    if (g_gravityMul != 1.0f) {
        if (!g_gravityTouched) {
            g_gravityOrig = game::GetGravity();
            if (g_gravityOrig < 1.0f || g_gravityOrig > 30.0f) g_gravityOrig = 9.81f;
            g_gravityTouched = true;
        }
        float want = g_gravityOrig * g_gravityMul;
        if (game::GetGravity() != want) game::SetGravity(want);
    } else if (g_gravityTouched) {
        game::SetGravity(g_gravityOrig);
        g_gravityTouched = false;
    }
}

bool g_loggedRace = false;

}  // namespace

namespace features {

void Init(const char* iniPath) {
    strncpy_s(g_ini, iniPath, _TRUNCATE);
    LoadSettings();
    g_freezeCops.value = 1;
    g_copsWin.value = 1;
    g_bustRadius.value = 0.0f;
    g_radarFwd.value = 1.0e6f;
    g_radarRev.value = -1.0e6f;
    g_glueSlow.value = 0.0f;
    g_glueFast.value = 0.0f;
    input::SetBindings(S.toggleVk, S.boostVk, S.slowVk, S.jumpVk);
    input::SetFreecamKey(S.freecamVk);
    input::SetScreenshotKey(S.shotVk);
    input::SetAutopilotKey(S.apVk);
    ap::Install();
    world::Install();
    game::SetCopsEverywhere(S.copsMode, S.copsBig);  // early: the memory for cars is reserved when the game starts
    replay::Install();
    phys::Install();
    if (g_chassisFixIni) phys::SetChassisFix(true);
    audio::Install();  // before the race loads its cars
    InstallIdleIntroHook();
    InstallPadWarningHook();
    InstallCtlHook();  // at start, while no AI runs: patching it later from the render thread could race the sim thread
    InstallTrafficSpawnHook();  // same reason; passes everything through until a car is removed
    InstallTiltHook();          // same reason; adds nothing while the gravity direction is normal
    replay::InstallPauseButton();
    replay::InstallAfterRace();
    if (g_openTree) game::SetArg(game::ARG_OPENTREE, true);  // a switch the game reads live; the INI keeps it across starts
    overlay3d::Install();
    game::InstallCutContent((unsigned)S.cutContent);  // before the game reads its car catalog
}

void RaceFlowFrame();

void OnFrame(IDirect3DDevice8* dev) {
    shot::OnFrameStart(dev);  // before anything is drawn on top: the picture has no menu in it
    lightcheck::OnPresent(dev);
    g_frameTid = GetCurrentThreadId();
    overlay3d::SetWatched(WatchedCar());
    double now = util::Seconds();
    float dt = g_lastT > 0 ? (float)(now - g_lastT) : 0.016f;
    if (dt > 0.1f) dt = 0.1f;
    g_lastT = now;

    game::FreeCamRestore();  // the frame is drawn: the camera controller gets its own values back
    hooks::PollDeviceHooks();
    if (g_allCopCars && game::Ok()) game::AllowAllCopCars();
    if (game::Ok()) { ApplyHud(); ApplyLetterbox(); world::OnFrame(); replay::OnFrame(g_menu.IsOpen()); audio::OnFrame(); }
    if (g_cruiseDropped) {
        g_cruiseDropped = false;
        g_menu.Notify(L("Tempomat aus (gebremst)", "Cruise control off (braked)"));
    }
    game::SetPatch(game::PATCH_SPIKES_PLAYER, g_noSpikes || g_noDamage);
    spikes::noHarm = g_noSpikes || g_noDamage;
    game::SetPatch(game::PATCH_COPDRIVER, g_copDriver);
    RaceFlowFrame();
    g_in = input::Poll(g_menu.IsOpen(), now);
    if (g_in.toggle) {
        if (g_menu.IsOpen()) {
            g_menu.Close();
            SaveSettings();
        } else {
            g_menu.Open(MainPage);
        }
    }
    bool open = g_menu.IsOpen();
    if (g_in.freecamPressed && game::Ok()) {
        if (g_photo || (!g_freecam && g_f7Mode == 0)) TogglePhoto(g_menu);
        else ToggleFreecam(g_menu);
        open = g_menu.IsOpen();
    }
    if (g_in.screenshotPressed) TakeShot();
    if (g_in.autopilotPressed && game::Ok()) {
        ap::cfg.on = !ap::cfg.on;
        if (ap::cfg.on) g_cruise = false;
        util::Log("Autopilot %s (%.0f km/h)", ap::cfg.on ? "an" : "aus", ap::cfg.kmh);
        g_menu.Notify(ap::cfg.on ? F(L("Autopilot an - %.0f %s", "Autopilot on - %.0f %s"), ToUnit(ap::cfg.kmh / 3.6f), Unit()).c_str()
                                 : L("Autopilot aus", "Autopilot off"));
    }
    {
        char why[320];
        if (replay::TakeStopNotice(why, sizeof(why), S.lang == 1)) g_menu.NotifyLong(12.0, why);
    }
    if (ap::g_gaveUp) {
        ap::g_gaveUp = false;
        g_menu.Notify(L("Autopilot aufgegeben - drei Resets ohne Erfolg", "Autopilot gave up - three resets without success"));
    }
    {
        std::string file;
        bool ok;
        while (shot::TakeResult(file, ok)) {
            if (ok) g_menu.Notify(L("Screenshot gespeichert: %s", "Screenshot saved: %s"), file.c_str());
            else g_menu.Notify(L("Screenshot fehlgeschlagen (siehe Log)", "Screenshot failed (see log)"));
        }
        while (lightcheck::TakeResult(file, ok))
            g_menu.Notify(ok ? L("Prüfbilder gespeichert: %s", "Test pictures saved: %s") : L("Prüfbilder unvollständig: %s", "Test pictures incomplete: %s"), file.c_str());
    }
    hooks::SetBlockGameInput((open && S.blockInput) || (g_freecam && !open));
    PadFrame(open, now);

    bool bullet = false;
    if (game::Ok()) {
        uintptr_t car = game::PlayerCar();
        g_boostHeld = g_in.boostHeld && !open && !g_freecam;
        ChaosFrame();
        FireworksFrame();
        SpotsFrame();
        TimestopFrame();
        AllOutFrame();
        if (g_openTree && !game::GetArg(game::ARG_OPENTREE)) game::SetArg(game::ARG_OPENTREE, true);  // in case the parser ran after us
        bullet = ApplyTimeScale(open, car != 0);
        ApplyGravity();
        TiltFrame();
        if (car && g_jump && g_in.jumpPressed && !open && !g_freecam) Jump(car);
        if (g_freecam) {
            if (car) UpdateFreecam(dt, open);
            else StopFreecam();
        }
        {  // the automatic replay after the race: the cinema camera takes over once, and lets go afterwards
            static bool startedByUs = false;
            bool autoPlay = replay::AutoPlaying();
            if (autoPlay && g_afterRaceCinema && car && !cinema::Active() && !g_freecam && !startedByUs) startedByUs = cinema::Start(car);
            if (!autoPlay && startedByUs) {
                startedByUs = false;
                if (cinema::Active()) cinema::Stop();
            }
        }
        if (cinema::Active()) cinema::Update(car ? WatchedCar() : 0);

        if (!g_loggedRace && car) {
            g_loggedRace = true;
            util::Log("Rennen erkannt - automatische Diagnose:");
            DumpDiag();
        } else if (g_loggedRace && !car) {
            g_loggedRace = false;
            for (Waypoint& w : g_wp) w.have = false;  // waypoints belong to the track of that race
            g_frozenMask = 0;
            g_spectate = -1;         // the game sets up the camera again for the next race
            StopFreecam();
        }
        if (g_spectate >= 0 && !game::CarAt(g_spectate)) StopSpectating();
        if (car) StreamingGuard(car, now);
        int clock = car ? util::ReadOr<int>(game::kRaceClockTicks, 0) : -1;
        if (car && g_lastRaceClock > 120 && clock + 60 < g_lastRaceClock) {
            util::Log("Rennneustart erkannt (Rennuhr %d -> %d)", g_lastRaceClock, clock);
            g_frozenMask = 0;
            StopSpectating();
            g_frozenRaceClock = -1;
            g_menu.Notify(L("Neustart erkannt - festgehaltene Autos freigegeben", "Restart detected - held cars released"));
        }
        g_lastRaceClock = clock;
    }

    g_menu.theme = S.theme;
    g_menu.rightSide = S.rightSide;
    g_menu.foldSections = S.foldSections;
    g_r.SetUserScale(S.scale);
    if (!g_r.BeginFrame(dev)) return;
    DrawTelemetry(g_r);
    DrawOverlay(g_r, bullet);
    g_menu.Frame(g_r, g_in, now, dt);
    g_menu.DrawToasts(g_r, now);
    g_r.EndFrame();
    shot::OnFrameEnd(dev);  // screenshots with the menu: the frame is complete now
}

void OnLostDevice() {
    g_r.OnLostDevice();
    overlay3d::OnLostDevice();
    world::DeviceReset();
}

// A car whose physics ini was missing has RedLine (car+0x294) = 0; the engine sound computes
// rpm * 127 / RedLine (0x51B0F0) and crashes with an integer division by zero. Give it a sane value.
void RedLineGuard() {
    static uintptr_t fixed[game::kMaxCars];
    for (int i = 0; i < game::kMaxCars; ++i) {
        uintptr_t c = game::CarAt(i);
        if (!c) continue;
        int red = util::ReadOr<int>(c + 0x294, 1);
        if (red > 0) continue;
        util::Write<int>(c + 0x294, 6000);
        if (fixed[i] != c) {
            fixed[i] = c;
            util::Log("Schutz: Auto %d (%08X) hatte RedLine %d - auf 6000 gesetzt (Physik-ini fehlte?)", i, (unsigned)c, red);
        }
    }
}

void OnPreTick(int tick) {
    (void)tick;
    g_tickTid = GetCurrentThreadId();
    game::FreeCamRestore();  // the simulation sees the camera controller's own values
    if (!game::Ok()) return;
    uintptr_t player = game::PlayerCar();
    if (g_skipCountdown && !util::ReadOr<uint8_t>(game::kRaceStarted, 1)) game::SkipCountdown();
    ap::cfg.freeRoam = g_freeRoam;
    ap::PreTick();
    if (ap::cfg.on) g_cruise = false;
    VehicleTick(player);
    phys::Tick(player);
    world::PreTick();
    TelemetryTick(player);
    OtherCarsTick(player);
    game::CalibrateAxes();

    static bool lastCops = false, lastAI = false;
    if (g_freezeCopsOn != lastCops || g_freezeAI != lastAI) {
        util::Log("Einfrieren: Cops %s, alle KI %s", g_freezeCopsOn ? "an" : "aus", g_freezeAI ? "an" : "aus");
        lastCops = g_freezeCopsOn, lastAI = g_freezeAI;
    }
    g_freezeCops.active = g_freezeCopsOn || g_freezeAI;
    g_freezeCops.Tick(game::kFreezeCops);
    game::SetRacerFreezeBypass(g_freezeCopsOn && !g_freezeAI);
    g_copsWin.Tick(game::kForceCopsWin);
    g_forceRoadblock.active = g_forceRoadblock.value != 0;
    g_forceRoadblock.Tick(game::kForceRoadblock);
    g_startLevel.active = g_startLevelSel > 0;
    g_startLevel.value = g_startLevelSel;
    g_startLevel.Tick(game::kStartChaseLevel);
    game::RushHeli();
    RedLineGuard();
    g_radarFwd.Tick(game::kRadarFwdMph);
    g_radarRev.Tick(game::kRadarRevMph);
    AiTick();
    for (ChaseVal& c : g_chaseVals) {
        if (!c.set) continue;
        if (c.addr == game::kRadarFwdMph && g_radarRev.active) continue;  // "radar ignores you" owns the limit
        ChaseWriteRaw(c, c.val * c.scale);
    }
    uintptr_t ai = game::AISystem();
    g_bustRadius.active = g_bustMode == 2;
    g_noBust = g_bustMode == 1;
    g_bustRadius.Tick(ai ? ai + game::AI_BUST_RADIUS : 0);
    g_glueSlow.Tick(ai ? ai + game::AI_GLUE_SLOWDOWN : 0);
    g_glueFast.Tick(ai ? ai + game::AI_GLUE_SPEEDUP : 0);
    ChaseTick();
}

// Free Roam lifetime: auto-on in Free Run, off when another race object shows up; patches follow the switches
void RaceFlowFrame() {
    game::RaceState st = game::GetRaceState();
    if (g_freeRoam && (!st.ok || (g_freeRoamRace && st.race != g_freeRoamRace))) {
        if (st.ok || !game::Ok() || !game::PlayerCar()) {
            g_freeRoam = false;
            g_freeRoamRace = 0;
            util::Log("Free Roam aus (anderes Rennen)");
        }
    }
    if (st.ok && S.freeRoamAuto && st.vt == game::kRaceVtFreeRun && g_freeRoamAutoRace != st.race) {
        g_freeRoamAutoRace = st.race;
        if (!g_freeRoam) {
            g_freeRoam = true;
            g_freeRoamRace = st.race;
            util::Log("Free Roam automatisch an (Free Run)");
            g_menu.Notify(L("Free Roam an - keine Runden, kein Rennende", "Free roam on - no laps, no race end"));
        }
    }
    game::SetPatch(game::PATCH_NOLAPS, g_freeRoam);
    game::SetPatch(game::PATCH_NOBUST, g_noBust);
    game::SetBustLimit(g_freeRoam && st.ok);
    game::SetCopsEverywhere(S.copsMode, S.copsBig);
}

void OnRaceInit() {
    if (!game::Ok()) return;
    util::Log("Rennstart: AISystem::InitializeRace");
    ApplyGarage();
}

// an arrest while the race goes on (free roam): see game::ReleaseAfterBust
void BustTick() {
    static bool inScene = false;
    bool scene = util::ReadOr<uint8_t>(game::kBustCinematic, 0) != 0;
    if (!scene && inScene) {
        game::RaceState st = game::GetRaceState();
        if (st.ok && st.endTick < 0 && !st.finalized && game::ReleaseAfterBust())
            g_menu.Notify(L("Verhaftet - die Fahrt geht weiter", "Busted - carry on driving"));
    }
    inScene = scene;
}

void OnPostTick(int tick) {
    (void)tick;
    if (!game::Ok()) return;
    BustTick();
    copwreck::Install();
    copwreck::OnPostTick();
    spikes::Install();
    spikes::OnPostTick();
    if (spikes::TakeNews()) g_menu.Notify(L("Nagelband voraus!", "Spike strip ahead!"));
    int left = 0;
    if (copwreck::TakeNews(left)) {
        if (left <= 0) g_menu.Notify(L("Letzter Cop geschrottet - Verfolgung vorbei", "Last cop wrecked - the pursuit is over"));
        else g_menu.Notify(left == 1 ? L("Cop geschrottet - noch einer dran", "Cop wrecked - one left") : L("Cop geschrottet - noch %d dran", "Cop wrecked - %d left"), left);
    }
    if (g_freezeRaceClock) {
        // Below 600 ticks (10 s) the game refuses Car::Reset (0x4163A0) and the stuck check (0x416900),
        // so the clock is only held from 0:10 on.
        int now = util::ReadOr<int>(game::kRaceClockTicks, 0);
        if (g_frozenRaceClock >= 0 && now + 60 < g_frozenRaceClock) g_frozenRaceClock = -1;  // restart
        if (g_frozenRaceClock < 0) {
            if (now >= kClockHoldMin) g_frozenRaceClock = now;
        } else if (now != g_frozenRaceClock) util::Write<int>(game::kRaceClockTicks, g_frozenRaceClock);
    } else {
        g_frozenRaceClock = -1;
    }
}

}  // namespace features
