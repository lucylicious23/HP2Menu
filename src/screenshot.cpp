#include <windows.h>
#include <wincodec.h>
#include "d3d8min.h"
#include "screenshot.h"
#include "input.h"
#include "util.h"
#include <mutex>
#include <vector>

namespace shot {
namespace {

// own copies of the WIC GUIDs (no windowscodecs.lib / uuid.lib needed)
const GUID kClsidWicFactory = {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
const GUID kContainerPng = {0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}};
const GUID kFmt24bppBGR = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0c}};

volatile bool g_request = false;
volatile bool g_withMenu = false;  // grab after the menu has drawn instead of before
std::mutex g_mx;
std::vector<std::pair<std::string, bool>> g_results;
volatile LONG g_busy = 0;

struct Job {
    std::vector<uint8_t> px;  // BGR, top-down, w*3 per row
    int w = 0, h = 0;
    std::wstring path;
    std::string name;
    bool quiet = false;  // one of several: no message, does not count as busy
};

std::wstring FolderW() {
    static std::wstring cached;
    if (!cached.empty()) {
        CreateDirectoryW(cached.c_str(), nullptr);  // in case it was deleted meanwhile
        return cached;
    }
    typedef HRESULT(WINAPI * GetFolderFn)(HWND, int, HANDLE, DWORD, LPWSTR);
    static GetFolderFn fn = nullptr;
    if (!fn) {
        HMODULE sh = LoadLibraryA("shell32.dll");
        fn = sh ? (GetFolderFn)GetProcAddress(sh, "SHGetFolderPathW") : nullptr;
    }
    wchar_t base[MAX_PATH] = {};
    if (!fn || fn(nullptr, 0x27 /* CSIDL_MYPICTURES */, nullptr, 0, base) != S_OK) {
        GetModuleFileNameW(nullptr, base, MAX_PATH);  // fallback: next to the game
        wchar_t* s = wcsrchr(base, L'\\');
        if (s) *s = 0;
    }
    cached = std::wstring(base) + L"\\HP2Menu";
    CreateDirectoryW(cached.c_str(), nullptr);
    return cached;
}

std::string Narrow(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_ACP, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_ACP, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

bool SavePng(const Job& j) {
    typedef HRESULT(WINAPI * CoInitFn)(LPVOID, DWORD);
    typedef HRESULT(WINAPI * CoCreateFn)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
    typedef void(WINAPI * CoUninitFn)();
    HMODULE ole = LoadLibraryA("ole32.dll");
    if (!ole) return false;
    CoInitFn coInit = (CoInitFn)GetProcAddress(ole, "CoInitializeEx");
    CoCreateFn coCreate = (CoCreateFn)GetProcAddress(ole, "CoCreateInstance");
    CoUninitFn coUninit = (CoUninitFn)GetProcAddress(ole, "CoUninitialize");
    if (!coInit || !coCreate || !coUninit) return false;
    HRESULT init = coInit(nullptr, COINIT_MULTITHREADED);
    bool ok = false;
    IWICImagingFactory* fac = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    do {
        if (FAILED(coCreate(kClsidWicFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), (void**)&fac))) break;
        if (FAILED(fac->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(j.path.c_str(), GENERIC_WRITE))) break;
        if (FAILED(fac->CreateEncoder(kContainerPng, nullptr, &enc)) || FAILED(enc->Initialize(stream, WICBitmapEncoderNoCache))) break;
        if (FAILED(enc->CreateNewFrame(&frame, &props)) || FAILED(frame->Initialize(props))) break;
        if (FAILED(frame->SetSize(j.w, j.h))) break;
        WICPixelFormatGUID fmt = kFmt24bppBGR;
        if (FAILED(frame->SetPixelFormat(&fmt)) || memcmp(&fmt, &kFmt24bppBGR, sizeof fmt) != 0) break;
        if (FAILED(frame->WritePixels(j.h, j.w * 3, (UINT)j.px.size(), (BYTE*)j.px.data()))) break;
        if (FAILED(frame->Commit()) || FAILED(enc->Commit())) break;
        ok = true;
    } while (false);
    if (props) props->Release();
    if (frame) frame->Release();
    if (enc) enc->Release();
    if (stream) stream->Release();
    if (fac) fac->Release();
    if (SUCCEEDED(init)) coUninit();
    return ok;
}

bool SaveBmp(const Job& j, const std::wstring& path) {
    int row = (j.w * 3 + 3) & ~3;
    BITMAPFILEHEADER fh = {};
    BITMAPINFOHEADER ih = {};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof fh + sizeof ih;
    fh.bfSize = fh.bfOffBits + row * j.h;
    ih.biSize = sizeof ih;
    ih.biWidth = j.w;
    ih.biHeight = j.h;  // bottom-up
    ih.biPlanes = 1;
    ih.biBitCount = 24;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr;
    bool ok = WriteFile(f, &fh, sizeof fh, &wr, nullptr) && WriteFile(f, &ih, sizeof ih, &wr, nullptr);
    std::vector<uint8_t> line(row, 0);
    for (int y = j.h - 1; ok && y >= 0; --y) {
        memcpy(line.data(), j.px.data() + (size_t)y * j.w * 3, j.w * 3);
        ok = WriteFile(f, line.data(), row, &wr, nullptr) != 0;
    }
    CloseHandle(f);
    return ok;
}

DWORD WINAPI Worker(void* p) {
    Job* j = (Job*)p;
    double t0 = util::Seconds();
    bool ok = SavePng(*j);
    std::string name = j->name;
    if (!ok) {  // WIC missing or failed: plain BMP
        std::wstring bmp = j->path.substr(0, j->path.size() - 3) + L"bmp";
        DeleteFileW(j->path.c_str());
        ok = SaveBmp(*j, bmp);
        name = name.substr(0, name.size() - 3) + "bmp";
    }
    util::Log("Screenshot %dx%d -> %s (%s, %.0f ms)", j->w, j->h, name.c_str(), ok ? "ok" : "FEHLER", (util::Seconds() - t0) * 1000.0);
    bool quiet = j->quiet;
    if (!quiet) {
        std::lock_guard<std::mutex> lk(g_mx);
        g_results.push_back({name, ok});
    }
    delete j;
    if (!quiet) InterlockedExchange(&g_busy, 0);
    return 0;
}

bool Supported(D3DFORMAT f) {
    return f == D3DFMT_A8R8G8B8 || f == D3DFMT_X8R8G8B8 || f == D3DFMT_R5G6B5 || f == D3DFMT_X1R5G5B5 || f == D3DFMT_A1R5G5B5;
}

// copies a locked rectangle into tightly packed BGR
bool ReadSurface(IDirect3DSurface8* s, D3DFORMAT fmt, const RECT& r, std::vector<uint8_t>& out) {
    D3DLOCKED_RECT lr = {};
    if (s->LockRect(&lr, &r, D3DLOCK_READONLY) != D3D_OK || !lr.pBits) return false;
    int w = r.right - r.left, h = r.bottom - r.top;
    out.resize((size_t)w * h * 3);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = (const uint8_t*)lr.pBits + (size_t)y * lr.Pitch;
        uint8_t* dst = out.data() + (size_t)y * w * 3;
        if (fmt == D3DFMT_A8R8G8B8 || fmt == D3DFMT_X8R8G8B8) {
            for (int x = 0; x < w; ++x, src += 4, dst += 3) dst[0] = src[0], dst[1] = src[1], dst[2] = src[2];
        } else {
            const uint16_t* p = (const uint16_t*)src;
            for (int x = 0; x < w; ++x, dst += 3) {
                uint16_t v = p[x];
                int r5, g, b5;
                if (fmt == D3DFMT_R5G6B5) {
                    r5 = (v >> 11) & 31, g = (v >> 5) & 63, b5 = v & 31;
                    dst[1] = (uint8_t)((g << 2) | (g >> 4));
                } else {
                    r5 = (v >> 10) & 31, g = (v >> 5) & 31, b5 = v & 31;
                    dst[1] = (uint8_t)((g << 3) | (g >> 2));
                }
                dst[0] = (uint8_t)((b5 << 3) | (b5 >> 2));
                dst[2] = (uint8_t)((r5 << 3) | (r5 >> 2));
            }
        }
    }
    s->UnlockRect();
    return true;
}

// 1st choice: back buffer -> system memory copy; 2nd: front buffer (always A8R8G8B8, desktop sized when windowed)
bool Grab(IDirect3DDevice8* dev, Job& j, const char*& how) {
    IDirect3DSurface8* bb = nullptr;
    if (dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb) == D3D_OK && bb) {
        D3DSURFACE_DESC d = {};
        bool ok = false;
        if (bb->GetDesc(&d) == D3D_OK && d.MultiSampleType == 0 && Supported(d.Format)) {
            IDirect3DSurface8* img = nullptr;
            if (dev->CreateImageSurface(d.Width, d.Height, d.Format, &img) == D3D_OK && img) {
                RECT r = {0, 0, (LONG)d.Width, (LONG)d.Height};
                if (dev->CopyRects(bb, nullptr, 0, img, nullptr) == D3D_OK && ReadSurface(img, d.Format, r, j.px)) {
                    j.w = d.Width, j.h = d.Height;
                    ok = true;
                }
                img->Release();
            }
        }
        bb->Release();
        if (ok) {
            how = "Backbuffer";
            return true;
        }
    }
    D3DDISPLAYMODE m = {};
    if (dev->GetDisplayMode(&m) != D3D_OK || !m.Width || !m.Height) return false;
    IDirect3DSurface8* img = nullptr;
    if (dev->CreateImageSurface(m.Width, m.Height, D3DFMT_A8R8G8B8, &img) != D3D_OK || !img) return false;
    bool ok = false;
    if (dev->GetFrontBuffer(img) == D3D_OK) {
        RECT r = {0, 0, (LONG)m.Width, (LONG)m.Height};
        HWND wnd = input::GameWindow();
        RECT c;
        if (wnd && GetClientRect(wnd, &c)) {  // windowed: crop the game's client area out of the monitor image
            POINT tl = {0, 0};
            ClientToScreen(wnd, &tl);
            MONITORINFO mi = {sizeof mi};
            if (GetMonitorInfoA(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &mi)) tl.x -= mi.rcMonitor.left, tl.y -= mi.rcMonitor.top;
            RECT g = {tl.x, tl.y, tl.x + c.right, tl.y + c.bottom};
            if (g.left < 0) g.left = 0;
            if (g.top < 0) g.top = 0;
            if (g.right > (LONG)m.Width) g.right = m.Width;
            if (g.bottom > (LONG)m.Height) g.bottom = m.Height;
            if (g.right - g.left > 16 && g.bottom - g.top > 16) r = g;
        }
        if (ReadSurface(img, D3DFMT_A8R8G8B8, r, j.px)) {
            j.w = r.right - r.left, j.h = r.bottom - r.top;
            ok = true;
        }
    }
    img->Release();
    how = "Frontbuffer";
    return ok;
}

bool GrabSafe(IDirect3DDevice8* dev, Job& j, const char*& how) {
    __try {
        return Grab(dev, j, how);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

void Request(bool withMenu) {
    g_withMenu = withMenu;
    g_request = true;
}

static void Capture(IDirect3DDevice8* dev);

void OnFrameStart(IDirect3DDevice8* dev) {
    if (g_request && !g_withMenu) Capture(dev);
}

void OnFrameEnd(IDirect3DDevice8* dev) {
    if (g_request && g_withMenu) Capture(dev);
}

static void Capture(IDirect3DDevice8* dev) {
    g_request = false;
    if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) {
        std::lock_guard<std::mutex> lk(g_mx);
        g_results.push_back({"", false});  // still writing the previous one
        return;
    }
    Job* j = new Job;
    const char* how = "";
    bool ok = GrabSafe(dev, *j, how);
    if (!ok || j->w <= 0 || j->h <= 0) {
        util::Log("Screenshot: Bild konnte nicht gelesen werden (%s)", how);
        delete j;
        InterlockedExchange(&g_busy, 0);
        std::lock_guard<std::mutex> lk(g_mx);
        g_results.push_back({"", false});
        return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf_s(name, L"HP2_%04d%02d%02d_%02d%02d%02d_%03d.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    j->path = FolderW() + L"\\" + name;
    j->name = Narrow(name);
    util::Log("Screenshot gelesen: %dx%d über %s", j->w, j->h, how);
    HANDLE th = CreateThread(nullptr, 0, Worker, j, 0, nullptr);
    if (th) {
        CloseHandle(th);
    } else {
        delete j;
        InterlockedExchange(&g_busy, 0);
    }
}

bool SaveSmall(IDirect3DDevice8* dev, const std::string& path) {
    Job* j = new Job;
    const char* how = "";
    if (!GrabSafe(dev, *j, how) || j->w < 4 || j->h < 4) {
        delete j;
        return false;
    }
    int w = j->w / 2, h = j->h / 2;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) memmove(&j->px[((size_t)y * w + x) * 3], &j->px[((size_t)y * 2 * j->w + x * 2) * 3], 3);
    j->px.resize((size_t)w * h * 3);
    j->w = w, j->h = h, j->quiet = true;
    wchar_t wide[MAX_PATH] = {};
    MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, wide, MAX_PATH - 1);
    j->path = wide, j->name = path.substr(path.find_last_of('\\') + 1);
    HANDLE th = CreateThread(nullptr, 0, Worker, j, 0, nullptr);
    if (!th) {
        delete j;
        return false;
    }
    CloseHandle(th);
    return true;
}

bool TakeResult(std::string& file, bool& ok) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_results.empty()) return false;
    file = g_results.front().first;
    ok = g_results.front().second;
    g_results.erase(g_results.begin());
    return true;
}

std::string Folder() { return Narrow(FolderW()); }

void OpenFolder() {
    typedef HINSTANCE(WINAPI * ShellExecFn)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
    HMODULE sh = LoadLibraryA("shell32.dll");
    ShellExecFn fn = sh ? (ShellExecFn)GetProcAddress(sh, "ShellExecuteW") : nullptr;
    if (fn) fn(nullptr, L"open", FolderW().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

}  // namespace shot
