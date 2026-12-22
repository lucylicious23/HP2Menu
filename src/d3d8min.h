// Minimal Direct3D 8 declarations for HP2Menu (no DirectX SDK needed).
// Only the interfaces/values the menu uses; vtable order follows the original d3d8.h exactly,
// unused methods are placeholders that only keep their slot.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>

typedef DWORD D3DFORMAT;
typedef DWORD D3DPOOL;
typedef DWORD D3DDEVTYPE;
typedef DWORD D3DMULTISAMPLE_TYPE;
typedef DWORD D3DSWAPEFFECT;
typedef DWORD D3DRESOURCETYPE;
typedef DWORD D3DRENDERSTATETYPE;
typedef DWORD D3DTEXTURESTAGESTATETYPE;
typedef DWORD D3DPRIMITIVETYPE;
typedef DWORD D3DBACKBUFFER_TYPE;
typedef DWORD D3DSTATEBLOCKTYPE;

#define D3D_OK 0

struct D3DPRESENT_PARAMETERS {
    UINT BackBufferWidth, BackBufferHeight;
    D3DFORMAT BackBufferFormat;
    UINT BackBufferCount;
    D3DMULTISAMPLE_TYPE MultiSampleType;
    D3DSWAPEFFECT SwapEffect;
    HWND hDeviceWindow;
    BOOL Windowed;
    BOOL EnableAutoDepthStencil;
    D3DFORMAT AutoDepthStencilFormat;
    DWORD Flags;
    UINT FullScreen_RefreshRateInHz;
    UINT FullScreen_PresentationInterval;
};

struct D3DSURFACE_DESC {  // D3D8 layout (has Size, no MultiSampleQuality)
    D3DFORMAT Format;
    D3DRESOURCETYPE Type;
    DWORD Usage;
    D3DPOOL Pool;
    UINT Size;
    D3DMULTISAMPLE_TYPE MultiSampleType;
    UINT Width, Height;
};

struct D3DLOCKED_RECT { INT Pitch; void* pBits; };
struct D3DDISPLAYMODE { UINT Width, Height, RefreshRate; D3DFORMAT Format; };
struct D3DVIEWPORT8 { DWORD X, Y, Width, Height; float MinZ, MaxZ; };

#define P_(n) virtual void STDMETHODCALLTYPE _slot##n() = 0;

struct IDirect3D8 : IUnknown {};  // only used as an opaque pointer (CreateDevice is slot 15)

struct IDirect3DDevice8;

struct IDirect3DSurface8 : IUnknown {
    P_(3) P_(4) P_(5) P_(6) P_(7)                                             // GetDevice..GetContainer
    virtual HRESULT STDMETHODCALLTYPE GetDesc(D3DSURFACE_DESC* desc) = 0;      // 8
    virtual HRESULT STDMETHODCALLTYPE LockRect(D3DLOCKED_RECT* lr, const RECT* r, DWORD flags) = 0;  // 9
    virtual HRESULT STDMETHODCALLTYPE UnlockRect() = 0;                                              // 10
};

struct IDirect3DTexture8 : IUnknown {
    P_(3) P_(4) P_(5) P_(6) P_(7) P_(8) P_(9) P_(10)                         // IDirect3DResource8
    P_(11) P_(12) P_(13)                                                      // IDirect3DBaseTexture8
    P_(14) P_(15)                                                             // GetLevelDesc, GetSurfaceLevel
    virtual HRESULT STDMETHODCALLTYPE LockRect(UINT level, D3DLOCKED_RECT* lr, const RECT* r, DWORD flags) = 0;  // 16
    virtual HRESULT STDMETHODCALLTYPE UnlockRect(UINT level) = 0;                                               // 17
    P_(18)
};

struct IDirect3DDevice8 : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE TestCooperativeLevel() = 0;  // 3
    P_(4) P_(5) P_(6) P_(7)
    virtual HRESULT STDMETHODCALLTYPE GetDisplayMode(D3DDISPLAYMODE* mode) = 0;  // 8
    P_(9) P_(10) P_(11) P_(12) P_(13)
    virtual HRESULT STDMETHODCALLTYPE Reset(D3DPRESENT_PARAMETERS* pp) = 0;                                       // 14
    virtual HRESULT STDMETHODCALLTYPE Present(const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty) = 0;  // 15
    virtual HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT i, D3DBACKBUFFER_TYPE type, IDirect3DSurface8** out) = 0;  // 16
    P_(17) P_(18) P_(19)
    virtual HRESULT STDMETHODCALLTYPE CreateTexture(UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                                                    IDirect3DTexture8** out) = 0;                                    // 20
    P_(21) P_(22) P_(23) P_(24) P_(25) P_(26)
    virtual HRESULT STDMETHODCALLTYPE CreateImageSurface(UINT w, UINT h, D3DFORMAT fmt, IDirect3DSurface8** out) = 0;  // 27
    virtual HRESULT STDMETHODCALLTYPE CopyRects(IDirect3DSurface8* src, const RECT* srcRects, UINT n, IDirect3DSurface8* dst,
                                                const POINT* dstPoints) = 0;                                      // 28
    P_(29)
    virtual HRESULT STDMETHODCALLTYPE GetFrontBuffer(IDirect3DSurface8* dst) = 0;                                 // 30
    virtual HRESULT STDMETHODCALLTYPE SetRenderTarget(IDirect3DSurface8* rt, IDirect3DSurface8* ds) = 0;          // 31
    virtual HRESULT STDMETHODCALLTYPE GetRenderTarget(IDirect3DSurface8** out) = 0;                               // 32
    virtual HRESULT STDMETHODCALLTYPE GetDepthStencilSurface(IDirect3DSurface8** out) = 0;                        // 33
    virtual HRESULT STDMETHODCALLTYPE BeginScene() = 0;                                                           // 34
    virtual HRESULT STDMETHODCALLTYPE EndScene() = 0;                                                             // 35
    P_(36)
    virtual HRESULT STDMETHODCALLTYPE SetTransform(DWORD state, const float* m) = 0;                              // 37 (D3DMATRIX)
    P_(38) P_(39)
    virtual HRESULT STDMETHODCALLTYPE SetViewport(const D3DVIEWPORT8* vp) = 0;                                    // 40
    P_(41) P_(42) P_(43) P_(44) P_(45) P_(46) P_(47) P_(48) P_(49)
    virtual HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE s, DWORD v) = 0;                          // 50
    virtual HRESULT STDMETHODCALLTYPE GetRenderState(D3DRENDERSTATETYPE s, DWORD* v) = 0;                         // 51
    virtual HRESULT STDMETHODCALLTYPE BeginStateBlock() = 0;                                                      // 52
    virtual HRESULT STDMETHODCALLTYPE EndStateBlock(DWORD* token) = 0;                                            // 53
    virtual HRESULT STDMETHODCALLTYPE ApplyStateBlock(DWORD token) = 0;                                           // 54
    virtual HRESULT STDMETHODCALLTYPE CaptureStateBlock(DWORD token) = 0;                                         // 55
    virtual HRESULT STDMETHODCALLTYPE DeleteStateBlock(DWORD token) = 0;                                          // 56
    virtual HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE type, DWORD* token) = 0;                 // 57
    P_(58) P_(59) P_(60)
    virtual HRESULT STDMETHODCALLTYPE SetTexture(DWORD stage, IDirect3DTexture8* tex) = 0;                        // 61 (base texture)
    P_(62)
    virtual HRESULT STDMETHODCALLTYPE SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD v) = 0;  // 63
    P_(64) P_(65) P_(66) P_(67) P_(68) P_(69) P_(70)
    virtual HRESULT STDMETHODCALLTYPE DrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT minIndex, UINT verts, UINT start, UINT count) = 0;  // 71
    virtual HRESULT STDMETHODCALLTYPE DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT count, const void* data, UINT stride) = 0;  // 72
    P_(73) P_(74)
    virtual HRESULT STDMETHODCALLTYPE CreateVertexShader(const DWORD* decl, const DWORD* code, DWORD* handle, DWORD usage) = 0;  // 75
    virtual HRESULT STDMETHODCALLTYPE SetVertexShader(DWORD handle) = 0;                                          // 76
    virtual HRESULT STDMETHODCALLTYPE GetVertexShader(DWORD* handle) = 0;                                         // 77
    P_(78)
    virtual HRESULT STDMETHODCALLTYPE SetVertexShaderConstant(DWORD reg, const void* data, DWORD count) = 0;      // 79
    P_(80) P_(81) P_(82)
    virtual HRESULT STDMETHODCALLTYPE SetStreamSource(UINT stream, IUnknown* vb, UINT stride) = 0;                // 83
    virtual HRESULT STDMETHODCALLTYPE GetStreamSource(UINT stream, IUnknown** vb, UINT* stride) = 0;              // 84 (AddRef)
    virtual HRESULT STDMETHODCALLTYPE SetIndices(IUnknown* ib, UINT baseVertex) = 0;                              // 85
    virtual HRESULT STDMETHODCALLTYPE GetIndices(IUnknown** ib, UINT* baseVertex) = 0;                            // 86 (AddRef)
    P_(87)
    virtual HRESULT STDMETHODCALLTYPE SetPixelShader(DWORD handle) = 0;                                           // 88
    virtual HRESULT STDMETHODCALLTYPE GetPixelShader(DWORD* handle) = 0;                                          // 89
    P_(90) P_(91) P_(92) P_(93) P_(94) P_(95) P_(96)
};
#undef P_

// --- values (d3d8types.h) ---
#define D3DFVF_XYZ 0x002
#define D3DFVF_XYZRHW 0x004
#define D3DFVF_DIFFUSE 0x040
#define D3DFVF_TEX1 0x100
#define D3DBACKBUFFER_TYPE_MONO 0
#define D3DSBT_ALL 1
#define D3DPT_LINELIST 2
#define D3DPT_TRIANGLELIST 4
#define D3DTS_VIEW 2
#define D3DTS_PROJECTION 3
#define D3DTS_WORLD 256
#define D3DTS_TEXTURE0 16
#define D3DFMT_A8R8G8B8 21
#define D3DFMT_X8R8G8B8 22
#define D3DFMT_R5G6B5 23
#define D3DFMT_X1R5G5B5 24
#define D3DFMT_A1R5G5B5 25
#define D3DLOCK_READONLY 0x10
#define D3DPOOL_MANAGED 1

#define D3DRS_ZENABLE 7
#define D3DRS_FILLMODE 8
#define D3DRS_SHADEMODE 9
#define D3DRS_ZWRITEENABLE 14
#define D3DRS_ALPHATESTENABLE 15
#define D3DRS_SRCBLEND 19
#define D3DRS_DESTBLEND 20
#define D3DRS_CULLMODE 22
#define D3DRS_ALPHAREF 24
#define D3DRS_ALPHAFUNC 25
#define D3DRS_TEXTUREFACTOR 60
#define D3DRS_FOGCOLOR 34
#define D3DRS_FOGTABLEMODE 35
#define D3DRS_FOGDENSITY 38
#define D3DRS_RANGEFOGENABLE 48
#define D3DRS_FOGVERTEXMODE 140
#define D3DFOG_NONE 0
#define D3DFOG_EXP 1
#define D3DRS_BLENDOP 171
#define D3DRS_ZFUNC 23
#define D3DRS_ALPHABLENDENABLE 27
#define D3DRS_FOGENABLE 28
#define D3DRS_SPECULARENABLE 29
#define D3DRS_STENCILENABLE 52
#define D3DRS_WRAP0 128
#define D3DRS_CLIPPING 136
#define D3DRS_LIGHTING 137
#define D3DRS_COLORWRITEENABLE 168

#define D3DFILL_SOLID 3
#define D3DSHADE_GOURAUD 2
#define D3DCULL_NONE 1
#define D3DCMP_LESSEQUAL 4
#define D3DCMP_GREATER 5
#define D3DCMP_ALWAYS 8
#define D3DBLEND_ZERO 1
#define D3DBLEND_ONE 2
#define D3DBLEND_DESTCOLOR 9
#define D3DBLENDOP_ADD 1
#define D3DBLEND_SRCALPHA 5
#define D3DBLEND_INVSRCALPHA 6

#define D3DTSS_COLOROP 1
#define D3DTSS_COLORARG1 2
#define D3DTSS_COLORARG2 3
#define D3DTSS_ALPHAOP 4
#define D3DTSS_ALPHAARG1 5
#define D3DTSS_ALPHAARG2 6
#define D3DTSS_TEXCOORDINDEX 11
#define D3DTSS_ADDRESSU 13
#define D3DTSS_ADDRESSV 14
#define D3DTSS_MAGFILTER 16
#define D3DTSS_MINFILTER 17
#define D3DTSS_MIPFILTER 18
#define D3DTSS_TEXTURETRANSFORMFLAGS 24
#define D3DTSS_RESULTARG 28

#define D3DTOP_DISABLE 1
#define D3DTOP_SELECTARG1 2
#define D3DTOP_MODULATE 4
#define D3DTOP_MODULATE2X 5
#define D3DTOP_BLENDTEXTUREALPHA 13
#define D3DTA_DIFFUSE 0
#define D3DTA_CURRENT 1
#define D3DTA_TFACTOR 3
#define D3DTA_TEMP 5
#define D3DTSS_TCI_CAMERASPACEPOSITION 0x20000
#define D3DTA_TEXTURE 2
#define D3DTEXF_NONE 0
#define D3DTEXF_LINEAR 2
#define D3DTADDRESS_WRAP 1
#define D3DTADDRESS_CLAMP 3
#define D3DTTFF_DISABLE 0
#define D3DTTFF_COUNT2 2
#define D3DTTFF_COUNT4 4
#define D3DTTFF_PROJECTED 256
