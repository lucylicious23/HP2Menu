// menu_preview - draws every page of the menu into BMP files without running the game, and lists texts that do not fit.
//
// It compiles the real menu code against a small software Direct3D 8 device, so fonts, layout and texts are the real ones.
// The game's exe is loaded as plain data at its own address (never started) and gets a made-up race state, so that pages
// which need a race show their entries as well. Numbers on the pictures are therefore meaningless.
//
//   menu_preview.exe <NFSHP2.exe> <output folder> [de|en] [width height] [scale]
#include "../../src/util.h"
#include <map>
#include <set>
#include <string>
#include <vector>
#define private public
#include "../../src/renderer.h"
#include "../../src/menu.h"
#undef private
#include "../../src/features.cpp"

namespace {

// ------------------------------------------------------------------------------------------ software Direct3D 8
struct SoftTexture : IDirect3DTexture8 {
    UINT w = 0, h = 0;
    std::vector<DWORD> px;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { delete this; return 0; }
#define X(n) void STDMETHODCALLTYPE _slot##n() override {}
    X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) X(18)
    HRESULT STDMETHODCALLTYPE LockRect(UINT, D3DLOCKED_RECT* lr, const RECT*, DWORD) override {
        lr->pBits = px.data();
        lr->Pitch = (INT)(w * 4);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UnlockRect(UINT) override { return S_OK; }
};

int g_w = 1920, g_h = 1080;
std::vector<DWORD> g_fb;

struct SoftSurface : IDirect3DSurface8 {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    X(3) X(4) X(5) X(6) X(7)
    HRESULT STDMETHODCALLTYPE GetDesc(D3DSURFACE_DESC* d) override {
        memset(d, 0, sizeof *d);
        d->Width = g_w, d->Height = g_h, d->Format = D3DFMT_X8R8G8B8;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE LockRect(D3DLOCKED_RECT*, const RECT*, DWORD) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE UnlockRect() override { return S_OK; }
} g_surface;

struct V { float x, y, z, rhw; DWORD c; float u, v; };

struct SoftDevice : IDirect3DDevice8 {
    SoftTexture* tex = nullptr;
    bool paint = false;  // only the pictures that get saved are painted, everything else is just measured
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    X(4) X(5) X(6) X(7) X(9) X(10) X(11) X(12) X(13) X(17) X(18) X(19) X(21) X(22) X(23) X(24) X(25) X(26) X(29) X(36) X(38) X(39)
    X(41) X(42) X(43) X(44) X(45) X(46) X(47) X(48) X(49) HRESULT STDMETHODCALLTYPE GetRenderState(D3DRENDERSTATETYPE, DWORD* v) override { return *v = 0, S_OK; } X(58) X(59) X(60) X(62) X(64) X(65) X(66) X(67) X(68)
    X(69) X(70) X(73) X(74) X(78) X(80) X(81) X(82) X(87) X(90) X(91) X(92) X(93) X(94) X(95) X(96)
#undef X
    HRESULT STDMETHODCALLTYPE TestCooperativeLevel() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetDisplayMode(D3DDISPLAYMODE*) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE Reset(D3DPRESENT_PARAMETERS*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Present(const RECT*, const RECT*, HWND, const RGNDATA*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface8** o) override { *o = &g_surface; return S_OK; }
    HRESULT STDMETHODCALLTYPE CreateTexture(UINT w, UINT h, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture8** o) override {
        auto* t = new SoftTexture;
        t->w = w, t->h = h, t->px.resize((size_t)w * h);
        *o = t;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateImageSurface(UINT, UINT, D3DFORMAT, IDirect3DSurface8**) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE CopyRects(IDirect3DSurface8*, const RECT*, UINT, IDirect3DSurface8*, const POINT*) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE GetFrontBuffer(IDirect3DSurface8*) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE SetRenderTarget(IDirect3DSurface8*, IDirect3DSurface8*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetRenderTarget(IDirect3DSurface8** o) override { *o = &g_surface; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetDepthStencilSurface(IDirect3DSurface8** o) override { *o = nullptr; return E_FAIL; }
    HRESULT STDMETHODCALLTYPE BeginScene() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE EndScene() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTransform(DWORD, const float*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetViewport(const D3DVIEWPORT8*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE BeginStateBlock() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE EndStateBlock(DWORD* t) override { *t = 1; return S_OK; }
    HRESULT STDMETHODCALLTYPE CreateVertexShader(const DWORD*, const DWORD*, DWORD* h, DWORD) override { *h = 0; return E_FAIL; }
    HRESULT STDMETHODCALLTYPE GetVertexShader(DWORD* h) override { *h = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstant(DWORD, const void*, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetPixelShader(DWORD* h) override { *h = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE ApplyStateBlock(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE CaptureStateBlock(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DeleteStateBlock(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE, DWORD* t) override { *t = 1; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTexture(DWORD s, IDirect3DTexture8* t) override { if (s == 0) tex = (SoftTexture*)t; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTextureStageState(DWORD, D3DTEXTURESTAGESTATETYPE, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetVertexShader(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetStreamSource(UINT, IUnknown*, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetStreamSource(UINT, IUnknown** o, UINT*) override { *o = nullptr; return E_FAIL; }
    HRESULT STDMETHODCALLTYPE SetPixelShader(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitive(D3DPRIMITIVETYPE, UINT, UINT, UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetIndices(IUnknown*, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetIndices(IUnknown** o, UINT*) override { *o = nullptr; return E_FAIL; }

    void Tri(const V& a, const V& b, const V& c) {
        float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (area == 0 || !tex) return;
        int x0 = (int)floorf((std::min)({a.x, b.x, c.x})), x1 = (int)ceilf((std::max)({a.x, b.x, c.x}));
        int y0 = (int)floorf((std::min)({a.y, b.y, c.y})), y1 = (int)ceilf((std::max)({a.y, b.y, c.y}));
        x0 = (std::max)(x0, 0), y0 = (std::max)(y0, 0), x1 = (std::min)(x1, g_w - 1), y1 = (std::min)(y1, g_h - 1);
        auto topLeft = [&](const V& p, const V& q) { return area > 0 ? (p.y > q.y || (p.y == q.y && p.x < q.x)) : (p.y < q.y || (p.y == q.y && p.x > q.x)); };
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {  // D3D8: the pixel centre is the integer coordinate
                float w0 = ((b.x - x) * (c.y - y) - (b.y - y) * (c.x - x)) / area;
                float w1 = ((c.x - x) * (a.y - y) - (c.y - y) * (a.x - x)) / area;
                float w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < -1e-6f) continue;
                if ((w0 == 0 && !topLeft(b, c)) || (w1 == 0 && !topLeft(c, a)) || (fabsf(w2) <= 1e-6f && !topLeft(a, b))) continue;
                float u = w0 * a.u + w1 * b.u + w2 * c.u, v = w0 * a.v + w1 * b.v + w2 * c.v;
                int tx = (int)(u * tex->w), ty = (int)(v * tex->h);
                tx = tx < 0 ? 0 : tx >= (int)tex->w ? tex->w - 1 : tx, ty = ty < 0 ? 0 : ty >= (int)tex->h ? tex->h - 1 : ty;
                DWORD t = tex->px[(size_t)ty * tex->w + tx];
                float ch[4];
                for (int k = 0; k < 4; ++k) ch[k] = w0 * ((a.c >> (k * 8)) & 255) + w1 * ((b.c >> (k * 8)) & 255) + w2 * ((c.c >> (k * 8)) & 255);
                float al = ch[3] / 255.0f * ((t >> 24) / 255.0f);
                DWORD& d = g_fb[(size_t)y * g_w + x];
                DWORD o = 0;
                for (int k = 0; k < 3; ++k) o |= (DWORD)(ch[k] * al + ((d >> (k * 8)) & 255) * (1 - al) + 0.5f) << (k * 8);
                d = o;
            }
    }
    HRESULT STDMETHODCALLTYPE DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT n, const void* data, UINT) override {
        if (type != D3DPT_TRIANGLELIST || !paint) return S_OK;
        const V* v = (const V*)data;
        for (UINT i = 0; i < n; ++i) Tri(v[i * 3], v[i * 3 + 1], v[i * 3 + 2]);
        return S_OK;
    }
} g_dev;

void SaveBmp(const std::string& path, int cw, int ch) {
    BITMAPFILEHEADER fh = {};
    BITMAPINFOHEADER ih = {};
    ih.biSize = sizeof ih, ih.biWidth = cw, ih.biHeight = -ch, ih.biPlanes = 1, ih.biBitCount = 32;
    fh.bfType = 0x4D42, fh.bfOffBits = sizeof fh + sizeof ih, fh.bfSize = fh.bfOffBits + cw * ch * 4;
    if (FILE* f = fopen(path.c_str(), "wb")) {
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&ih, sizeof ih, 1, f);
        for (int y = 0; y < ch; ++y) fwrite(&g_fb[(size_t)y * g_w], 4, cw, f);
        fclose(f);
    }
}

// ------------------------------------------------------------------------------------------ a made-up race
bool MapGame(const char* exe) {
    FILE* f = fopen(exe, "rb");
    if (!f) return false;
    std::vector<uint8_t> file;
    uint8_t buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) file.insert(file.end(), buf, buf + n);
    fclose(f);
    auto* nt = (IMAGE_NT_HEADERS32*)(file.data() + ((IMAGE_DOS_HEADER*)file.data())->e_lfanew);
    auto* base = (uint8_t*)(uintptr_t)nt->OptionalHeader.ImageBase;
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery(base, &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;  // reserved by the parent process
    memcpy(base, file.data(), nt->OptionalHeader.SizeOfHeaders);
    auto* s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        memcpy(base + s[i].VirtualAddress, file.data() + s[i].PointerToRawData, (std::min)(s[i].SizeOfRawData, s[i].Misc.VirtualSize ? s[i].Misc.VirtualSize : s[i].SizeOfRawData));
    return true;
}

uint8_t* Block(size_t n) { return (uint8_t*)calloc(1, n); }

void FakeRace(int cars) {
    uint8_t *g = Block(0x1000), *cm = Block(0x1000), *gr = Block(0x4000);
    util::Write<uintptr_t>(game::kGame, (uintptr_t)g);
    *(uint8_t**)(g + game::GAME_CARMANAGER) = cm;
    *(uint8_t**)(g + game::GAME_GAMERULES) = gr;
    *(int*)(cm + game::CM_COUNT) = cars;
    *(int*)(gr + game::GR_SLOTCOUNT) = 1;
    *(int*)(gr + game::GR_SLOTS) = 1;
    for (int i = 0; i < cars; ++i) {
        uint8_t *car = Block(0x4000), *body = Block(0x1000);
        *(uintptr_t*)car = game::kCarVtable;
        *(uint8_t**)(car + game::CAR_BODY) = body;
        *(uint8_t*)(body + game::BODY_ACTIVE) = 1;
        *(float*)(body + game::BODY_VEL + 8) = 55.0f;
        *(uint8_t**)(cm + game::CM_CARS + i * 4) = car;
    }
}

// ------------------------------------------------------------------------------------------ walk
struct Problem { std::string where, what; };
std::vector<Problem> g_problems;
std::set<std::string> g_seen;
int g_part = 0, g_parts = 1;  // several processes can share the work: each walks its part of the main menu
std::string g_out;
int g_pages = 0, g_crashed = 0;

bool FrameGuarded(const MenuInput& in, double now) {
    __try {
        g_menu.Frame(g_r, in, now, 1.0f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool Step(const MenuInput& in, bool paint = false) {
    static double now = 100.0;
    now += 1.0;
    g_dev.paint = paint;
    if (paint) std::fill(g_fb.begin(), g_fb.end(), 0x00607078);
    g_menu.in_ = nullptr;
    if (!g_r.BeginFrame(&g_dev)) return false;
    bool ok = FrameGuarded(in, now);
    g_r.EndFrame();
    return ok;
}

std::string Clean(std::string s) {
    for (char& c : s)
        if (!isalnum((unsigned char)c)) c = '_';
    return s.substr(0, 40);
}

void Walk(const std::string& path, int depth) {
    size_t level = g_menu.stack_.size();
    Menu::Level here = g_menu.stack_.back();
    std::string id = std::to_string((uintptr_t)here.page) + "|" + here.sec + "|" + std::to_string(here.secOcc);
    if (!g_seen.insert(id).second || depth > 8) return;
    MenuInput none;
    if (!Step(none)) {
        g_problems.push_back({path, "page needs the running game (exception)"});
        ++g_crashed;
        return;
    }
    if (g_menu.stack_.size() != level) return;
    ++g_pages;
    // switch everything on once, so entries that only appear then are checked too, and try every value of every list
    std::set<std::string> found;
    auto collect = [&]() { for (const std::string& t : g_menu.Problems(g_r)) found.insert(t); };
    collect();
    for (int i = 0; i < (int)g_menu.items_.size() && i < 80; ++i) {
        Menu::Item it = g_menu.items_[i];
        g_menu.stack_.back().sel = i;
        MenuInput in;
        if (it.kind == Menu::K_TOGGLE && !it.on) in.accept = true;
        else if (it.kind == Menu::K_VALUE) in.right = true;
        else continue;
        int steps = it.kind == Menu::K_VALUE ? 40 : 1;
        std::string first = it.value;
        for (int k = 0; k < steps; ++k) {
            if (!Step(in) || g_menu.stack_.size() != level) break;
            Step(none);
            collect();
            if (i >= (int)g_menu.items_.size() || g_menu.items_[i].value == first) break;
        }
        while (g_menu.stack_.size() > level) g_menu.stack_.pop_back();
        if (g_menu.stack_.empty()) return;
        g_menu.open_ = true;
    }
    Step(none);
    const auto items = g_menu.items_;
    // the picture shows the entry with the longest description, the worst case for the page
    int longest = 0;
    for (int i = 0; i < (int)items.size(); ++i)
        if (items[i].desc.size() > items[longest].desc.size() && g_menu.Selectable(i)) longest = i;
    g_menu.stack_.back().sel = longest;
    Step(none, true);
    char num[16];
    sprintf_s(num, "%d%03d_", g_part, g_pages);
    SaveBmp(g_out + "\\" + num + Clean(path) + ".bmp", (std::min)(g_w, (int)(1000 * g_r.Scale())), g_h);
    collect();
    for (const std::string& p : found) g_problems.push_back({path, p});
    printf("%-60s %2d entries\n", path.c_str(), (int)items.size());
    for (int i = 0; i < (int)items.size(); ++i) {
        printf("      %s%s%s\n", items[i].label.c_str(), items[i].value.empty() ? "" : "  |  ", items[i].value.c_str());
        if (items[i].kind != Menu::K_SUB || (depth == 0 && i % g_parts != g_part)) continue;
        while (g_menu.stack_.size() > level) g_menu.stack_.pop_back();
        g_menu.stack_.back().sel = i;
        MenuInput acc;
        acc.accept = true;
        if (!Step(acc) || g_menu.stack_.size() <= level) continue;
        Walk(path + " > " + items[i].label, depth + 1);
    }
    while (g_menu.stack_.size() > level) g_menu.stack_.pop_back();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        printf("menu_preview <NFSHP2.exe> <output folder> [de|en] [width height] [scale]\n");
        return 2;
    }
    if (!getenv("HP2_PREVIEW_CHILD")) {  // the game's address range has to be ours before the heap grows into it
        SetEnvironmentVariableA("HP2_PREVIEW_CHILD", "1");
        STARTUPINFOA si = {sizeof si};
        PROCESS_INFORMATION pi;
        std::string cmd = GetCommandLineA();
        if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) return 3;
        if (!VirtualAllocEx(pi.hProcess, (void*)0x400000, game::kExeImageSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
            printf("cannot reserve the game's address range\n");
            TerminateProcess(pi.hProcess, 4);
            return 4;
        }
        ResumeThread(pi.hThread);
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        return (int)code;
    }
    SetConsoleOutputCP(CP_UTF8);
    g_out = argv[2];
    CreateDirectoryA(g_out.c_str(), nullptr);
    if (const char* p = getenv("HP2_PREVIEW_PART")) sscanf_s(p, "%d/%d", &g_part, &g_parts);  // e.g. 0/4
    if (argc > 5) g_w = atoi(argv[4]), g_h = atoi(argv[5]);
    g_fb.resize((size_t)g_w * g_h);
    util::LogInit((g_out + "\\preview" + std::to_string(g_part) + ".log").c_str());
    if (!MapGame(argv[1]) || !game::CheckExe((void*)0x400000)) {
        printf("this is not the supported NFSHP2.exe\n");
        return 5;
    }
    strcpy_s(g_ini, (g_out + "\\preview" + std::to_string(g_part) + ".ini").c_str());
    LoadSettings();
    S.lang = argc > 3 && !_stricmp(argv[3], "de") ? 1 : 0;
    if (argc > 6) S.scale = (float)atof(argv[6]);
    g_r.SetUserScale(S.scale);
    FakeRace(6);
    g_menu.Open(MainPage);
    g_menu.alpha_ = 1.0f;
    Walk(S.lang == 1 ? "Hauptmenue" : "Main menu", 0);
    printf("\n%d pages, %d need the running game, %d problems\n", g_pages, g_crashed, (int)g_problems.size());
    for (auto& p : g_problems) printf("  [%s] %s\n", p.where.c_str(), p.what.c_str());
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), g_problems.empty() ? 0 : 1);
}
