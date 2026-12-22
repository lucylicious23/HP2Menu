#include "hooks.h"
#include "game.h"
#include "input.h"
#include <cstring>

namespace {

hooks::Callbacks g_cb = {};
volatile bool g_block = false;
volatile uint8_t g_inject[256] = {};
volatile bool g_injectAny = false;
volatile bool g_muteJoy = false;

// ---------------------------------------------------------------- Direct3D 8
typedef IDirect3D8*(WINAPI* Direct3DCreate8Fn)(UINT);
typedef HRESULT(STDMETHODCALLTYPE* CreateDeviceFn)(IDirect3D8*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                                   IDirect3DDevice8**);
typedef HRESULT(STDMETHODCALLTYPE* PresentFn)(IDirect3DDevice8*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT(STDMETHODCALLTYPE* ResetFn)(IDirect3DDevice8*, D3DPRESENT_PARAMETERS*);

Direct3DCreate8Fn oDirect3DCreate8 = nullptr;
CreateDeviceFn oCreateDevice = nullptr;
PresentFn oPresent = nullptr;
ResetFn oReset = nullptr;
WNDPROC oWndProc = nullptr;
HWND g_wnd = nullptr;
bool g_inFrame = false;

LRESULT CALLBACK HookWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEWHEEL) input::AddWheel((short)HIWORD(wp));
    if (g_block) {
        switch (msg) {
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_CHAR:
            return 0;  // keep menu keys away from the game's own UI (Alt combos still pass)
        default:
            break;
        }
    }
    return CallWindowProcA(oWndProc, h, msg, wp, lp);
}

void HookWindow(HWND hwnd) {
    if (!hwnd || hwnd == g_wnd) return;
    g_wnd = hwnd;
    input::SetGameWindow(hwnd);
    oWndProc = (WNDPROC)SetWindowLongA(hwnd, GWL_WNDPROC, (LONG)(LONG_PTR)HookWndProc);
    util::Log("Fenster %p gehookt (alter WndProc %p)", hwnd, oWndProc);
}

HRESULT STDMETHODCALLTYPE HookPresent(IDirect3DDevice8* dev, const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty) {
    if (!g_inFrame && g_cb.onFrame && dev->TestCooperativeLevel() == D3D_OK) {
        g_inFrame = true;
        __try {
            g_cb.onFrame(dev);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            static int warned = 0;
            if (warned++ < 5) util::Log("Ausnahme im Menue-Frame abgefangen (Code %08X)", GetExceptionCode());
        }
        g_inFrame = false;
    }
    return oPresent(dev, src, dst, wnd, dirty);
}

HRESULT STDMETHODCALLTYPE HookReset(IDirect3DDevice8* dev, D3DPRESENT_PARAMETERS* pp) {
    if (g_cb.onLostDevice) g_cb.onLostDevice();
    HRESULT hr = oReset(dev, pp);
    util::Log("Device Reset %ux%u -> %08X", pp ? pp->BackBufferWidth : 0, pp ? pp->BackBufferHeight : 0, (unsigned)hr);
    return hr;
}

void HookDevice(IDirect3DDevice8* dev) {
    void** vt = *(void***)dev;
    void* p = util::PatchVTable(vt, 15, (void*)HookPresent);
    if (p) oPresent = (PresentFn)p;
    p = util::PatchVTable(vt, 14, (void*)HookReset);
    if (p) oReset = (ResetFn)p;
    util::Log("D3D8 Device %p: Present/Reset gehookt (vtable %p)", dev, vt);
}

HRESULT STDMETHODCALLTYPE HookCreateDevice(IDirect3D8* d3d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags,
                                           D3DPRESENT_PARAMETERS* pp, IDirect3DDevice8** out) {
    HRESULT hr = oCreateDevice(d3d, adapter, type, focus, flags, pp, out);
    util::Log("CreateDevice %ux%u %s -> %08X (Bild %d, Tiefe %d, Kantenglättung %d, Schalter %X)", pp ? pp->BackBufferWidth : 0, pp ? pp->BackBufferHeight : 0,
              (pp && pp->Windowed) ? "Fenster" : "Vollbild", (unsigned)hr, pp ? (int)pp->BackBufferFormat : 0, pp ? (int)pp->AutoDepthStencilFormat : 0, pp ? (int)pp->MultiSampleType : 0, (unsigned)flags);
    if (SUCCEEDED(hr) && out && *out) {
        HookDevice(*out);
        HookWindow(focus ? focus : (pp ? pp->hDeviceWindow : nullptr));
    }
    return hr;
}

IDirect3D8* WINAPI HookDirect3DCreate8(UINT sdk) {
    IDirect3D8* d3d = oDirect3DCreate8(sdk);
    if (d3d) {
        void* p = util::PatchVTable(*(void***)d3d, 15, (void*)HookCreateDevice);
        if (p) oCreateDevice = (CreateDeviceFn)p;
        util::Log("Direct3DCreate8(%u) -> %p, CreateDevice gehookt", sdk, d3d);
    }
    return d3d;
}

// ---------------------------------------------------------------- DirectInput 7 (vtable shared by all devices)
typedef HRESULT(STDMETHODCALLTYPE* GetDeviceStateFn)(void* self, DWORD cb, void* data);
typedef HRESULT(STDMETHODCALLTYPE* GetDeviceDataFn)(void* self, DWORD cbObj, void* rgdod, DWORD* inOut, DWORD flags);

// keyboard and joysticks may use different vtables, so keep the originals per vtable
struct DiVtable { void** vt; GetDeviceStateFn state; GetDeviceDataFn data; };
DiVtable g_di[4] = {};
int g_diCount = 0;

const DiVtable* FindDi(void* self) {
    void** vt = *(void***)self;
    for (int i = 0; i < g_diCount; ++i)
        if (g_di[i].vt == vt) return &g_di[i];
    return nullptr;
}

bool IsKeyboard(void* dev) { return dev && util::Ptr(game::kKeyboardDevice) == (uintptr_t)dev; }

bool IsJoystick(void* dev) {
    int n = util::ReadOr<int>(game::kJoyCount, 0);
    if (n < 0 || n > game::kJoyMax) n = game::kJoyMax;
    for (int i = 0; i < n; ++i)
        if (util::Ptr(game::kJoyTable + i * game::kJoyStride) == (uintptr_t)dev) return true;
    return false;
}

HRESULT STDMETHODCALLTYPE HookGetDeviceState(void* self, DWORD cb, void* data) {
    const DiVtable* d = FindDi(self);
    if (!d) return E_FAIL;  // cannot happen: we only patch vtables we recorded
    HRESULT hr = d->state(self, cb, data);
    if (!g_block && g_injectAny && SUCCEEDED(hr) && data && cb >= 256 && IsKeyboard(self)) {
        BYTE* p = (BYTE*)data;
        for (int i = 0; i < 256; ++i)
            if (g_inject[i]) p[i] |= 0x80;
    }
    if (!g_block && g_muteJoy && SUCCEEDED(hr) && data && (cb == 80 || cb == 272) && IsJoystick(self)) {
        BYTE* p = (BYTE*)data;  // DIJOYSTATE(2): POV hats centred, buttons released
        memset(p + 32, 0xFF, 16);
        memset(p + 48, 0, cb == 80 ? 32 : 128);
    }
    if (g_block && SUCCEEDED(hr) && data) {
        if (IsKeyboard(self)) {
            memset(data, 0, cb);
        } else if (IsJoystick(self) && (cb == 80 || cb == 272)) {
            // DIJOYSTATE(2): keep the axes, release POV hats and buttons
            BYTE* p = (BYTE*)data;
            memset(p + 32, 0xFF, 16);
            memset(p + 48, 0, cb == 80 ? 32 : 128);
        }
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE HookGetDeviceData(void* self, DWORD cbObj, void* rgdod, DWORD* inOut, DWORD flags) {
    const DiVtable* d = FindDi(self);
    if (!d) return E_FAIL;
    HRESULT hr = d->data(self, cbObj, rgdod, inOut, flags);
    if (g_block && SUCCEEDED(hr) && inOut && (IsKeyboard(self) || IsJoystick(self))) *inOut = 0;
    return hr;
}

void HookInputDevice(void* dev) {
    if (!dev) return;
    void** vt = util::ReadOr<void**>((uintptr_t)dev, nullptr);
    if (!vt || vt[9] == (void*)HookGetDeviceState) return;
    if (g_diCount >= 4) return;
    DiVtable& d = g_di[g_diCount];
    d.vt = vt;
    d.state = (GetDeviceStateFn)vt[9];
    d.data = (GetDeviceDataFn)vt[10];
    ++g_diCount;  // publish before patching, the hooks look the entry up
    util::PatchVTable(vt, 9, (void*)HookGetDeviceState);
    util::PatchVTable(vt, 10, (void*)HookGetDeviceData);
    util::Log("DirectInput-Geraet %p: GetDeviceState/GetDeviceData gehookt (vtable %p)", dev, vt);
}

// ---------------------------------------------------------------- Sim::Step call patch
typedef void(__cdecl* SimStepFn)(int);

void __cdecl HookSimStep(int tick) {
    if (g_cb.onPreTick) {
        __try { g_cb.onPreTick(tick); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    ((SimStepFn)game::kSimStep)(tick);
    if (g_cb.onPostTick) {
        __try { g_cb.onPostTick(tick); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

bool PatchSimStep() {
    BYTE expect[5] = {0xE8, 0, 0, 0, 0};
    *(int32_t*)(expect + 1) = (int32_t)(game::kSimStep - (game::kSimStepCallSite + 5));
    if (memcmp((void*)game::kSimStepCallSite, expect, 5) != 0) {
        util::Log("Sim::Step-Aufruf hat unerwartete Bytes - Tick-Hook aus");
        return false;
    }
    int32_t rel = (int32_t)((uintptr_t)HookSimStep - (game::kSimStepCallSite + 5));
    return game::WriteCode(game::kSimStepCallSite + 1, &rel, 4);
}

// ---------------------------------------------------------------- AISystem::InitializeRace (vtable slot 3)
typedef void(__fastcall* RaceInitFn)(void* self, void* edx);  // __thiscall without stack arguments

void __fastcall HookRaceInit(void* self, void* edx) {
    if (g_cb.onRaceInit) {
        __try { g_cb.onRaceInit(); } __except (EXCEPTION_EXECUTE_HANDLER) { util::Log("onRaceInit: Ausnahme"); }
    }
    ((RaceInitFn)game::kAIInitializeRace)(self, edx);
}

bool PatchRaceInit() {
    void** vt = (void**)game::kAISystemVtable;
    if ((uintptr_t)util::ReadOr<void*>((uintptr_t)&vt[3], nullptr) != game::kAIInitializeRace) {
        util::Log("AISystem-vtable sieht anders aus - Garage aus");
        return false;
    }
    return util::PatchVTable(vt, 3, (void*)HookRaceInit) != nullptr;
}

}  // namespace

namespace hooks {

bool Install(const Callbacks& cb) {
    g_cb = cb;
    HMODULE exe = GetModuleHandleA(nullptr);
    bool d3d = util::PatchIAT(exe, "d3d8.dll", "Direct3DCreate8", (void*)HookDirect3DCreate8, (void**)&oDirect3DCreate8);
    util::Log("IAT d3d8!Direct3DCreate8: %s", d3d ? "gehookt" : "NICHT gefunden");
    if (game::Ok()) {
        bool tick = PatchSimStep();
        util::Log("Sim::Step-Hook @ %08X: %s", (unsigned)game::kSimStepCallSite, tick ? "aktiv" : "fehlgeschlagen");
        bool init = PatchRaceInit();
        util::Log("InitializeRace-Hook (vtable %08X[3]): %s", (unsigned)game::kAISystemVtable, init ? "aktiv" : "fehlgeschlagen");
    }
    return d3d;
}

void SetBlockGameInput(bool block) { g_block = block; }
void SetMuteJoystickButtons(bool mute) { g_muteJoy = mute; }

void SetInjectedKeys(const uint8_t keys[256]) {
    bool any = false;
    for (int i = 0; i < 256; ++i) {
        g_inject[i] = keys[i];
        any = any || keys[i];
    }
    g_injectAny = any;
}

void PollDeviceHooks() {
    if (!game::Ok()) return;
    HookInputDevice((void*)util::Ptr(game::kKeyboardDevice));
    int n = util::ReadOr<int>(game::kJoyCount, 0);
    if (n < 0 || n > game::kJoyMax) n = 0;
    for (int i = 0; i < n; ++i) HookInputDevice((void*)util::Ptr(game::kJoyTable + i * game::kJoyStride));
}

}  // namespace hooks
